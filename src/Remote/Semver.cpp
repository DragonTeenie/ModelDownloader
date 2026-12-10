#include "Remote/Semver.hpp"

#include <cctype>
#include <vector>

namespace QuestSaber::Remote::Semver {

    std::string Version::ToString() const {
        auto s = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
        if (!pre.empty())
            s += "-" + pre;
        return s;
    }

    namespace {
        std::string_view Trim(std::string_view s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
                s.remove_prefix(1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
                s.remove_suffix(1);
            return s;
        }

        bool ParseNumber(std::string_view s, int& out) {
            if (s.empty() || s.size() > 9)
                return false;
            int value = 0;
            for (char c : s) {
                if (!std::isdigit(static_cast<unsigned char>(c)))
                    return false;
                value = value * 10 + (c - '0');
            }
            out = value;
            return true;
        }

        // A version with possibly missing/wildcard parts: "1", "1.2", "1.x", "*".
        struct Partial {
            Version version;
            int parts = 0;  // number of concrete numeric parts (0..3)
        };

        std::optional<Partial> ParsePartial(std::string_view text) {
            text = Trim(text);
            if (!text.empty() && (text.front() == 'v' || text.front() == 'V'))
                text.remove_prefix(1);
            Partial p;
            if (auto plus = text.find('+'); plus != std::string_view::npos)
                text = text.substr(0, plus);
            std::string_view core = text;
            if (auto dash = text.find('-'); dash != std::string_view::npos) {
                core = text.substr(0, dash);
                p.version.pre = std::string(text.substr(dash + 1));
                if (p.version.pre.empty())
                    return std::nullopt;
            }
            int* fields[3] = {&p.version.major, &p.version.minor, &p.version.patch};
            size_t pos = 0;
            for (int i = 0; i < 3; i++) {
                if (pos > core.size())
                    break;
                auto dot = core.find('.', pos);
                auto part = core.substr(pos, dot == std::string_view::npos ? std::string_view::npos : dot - pos);
                if (part == "x" || part == "X" || part == "*")
                    break;
                if (!ParseNumber(part, *fields[i]))
                    return std::nullopt;
                p.parts++;
                if (dot == std::string_view::npos) {
                    pos = core.size() + 1;
                    break;
                }
                pos = dot + 1;
            }
            if (p.parts < 3 && !p.version.pre.empty())
                return std::nullopt;
            return p;
        }

        struct Comparator {
            enum Op { Eq, Gt, Ge, Lt, Le } op;
            Version version;
        };

        bool Test(Comparator const& c, Version const& v) {
            int cmp = Compare(v, c.version);
            switch (c.op) {
                case Comparator::Eq: return cmp == 0;
                case Comparator::Gt: return cmp > 0;
                case Comparator::Ge: return cmp >= 0;
                case Comparator::Lt: return cmp < 0;
                case Comparator::Le: return cmp <= 0;
            }
            return false;
        }

        Version Bump(Version v, int part) {
            v.pre.clear();
            if (part == 0) {
                v = {v.major + 1, 0, 0, {}};
            } else if (part == 1) {
                v = {v.major, v.minor + 1, 0, {}};
            } else {
                v = {v.major, v.minor, v.patch + 1, {}};
            }
            return v;
        }

        // Expands one comparator token into primitive comparators.
        bool Expand(std::string_view token, std::vector<Comparator>& out) {
            token = Trim(token);
            if (token.empty() || token == "*" || token == "x" || token == "X")
                return true;
            std::string_view op;
            for (auto candidate : {">=", "<=", "^", "~", "=", ">", "<"}) {
                std::string_view c(candidate);
                if (token.starts_with(c)) {
                    op = c;
                    break;
                }
            }
            auto partial = ParsePartial(token.substr(op.size()));
            if (!partial)
                return false;
            auto v = partial->version;
            int parts = partial->parts;
            if (op.empty())
                op = "^";  // semver crate default
            if (op == "=" || ((op == "^" || op == "~") && parts == 0)) {
                if (parts == 0)
                    return true;
                if (parts == 3) {
                    out.push_back({Comparator::Eq, v});
                    return true;
                }
                out.push_back({Comparator::Ge, v});
                out.push_back({Comparator::Lt, Bump(v, parts - 1)});
                return true;
            }
            if (op == "^") {
                Version upper;
                if (v.major > 0 || parts == 1)
                    upper = Bump(v, 0);
                else if (v.minor > 0 || parts == 2)
                    upper = Bump(v, 1);
                else
                    upper = Bump(v, 2);
                out.push_back({Comparator::Ge, v});
                out.push_back({Comparator::Lt, upper});
                return true;
            }
            if (op == "~") {
                out.push_back({Comparator::Ge, v});
                out.push_back({Comparator::Lt, Bump(v, parts >= 2 ? 1 : 0)});
                return true;
            }
            if (op == ">") {
                if (parts == 0)
                    out.push_back({Comparator::Lt, {0, 0, 0, {}}});  // matches nothing
                else
                    out.push_back(parts == 3 ? Comparator{Comparator::Gt, v} : Comparator{Comparator::Ge, Bump(v, parts - 1)});
                return true;
            }
            if (op == ">=") {
                out.push_back({Comparator::Ge, v});
                return true;
            }
            if (op == "<") {
                out.push_back({Comparator::Lt, v});
                return true;
            }
            // "<="
            out.push_back(parts == 3 ? Comparator{Comparator::Le, v} : Comparator{Comparator::Lt, Bump(v, parts - 1)});
            return true;
        }

        // A "1.2.3 - 2.0.0" style hyphen range is not used by qmods; tokens are split on ',' and spaces.
        std::optional<bool> MatchSet(Version const& version, std::string_view set) {
            std::vector<Comparator> comparators;
            std::string token;
            auto flush = [&]() -> bool {
                bool ok = Expand(token, comparators);
                token.clear();
                return ok;
            };
            for (size_t i = 0; i < set.size(); i++) {
                char c = set[i];
                if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
                    // "> = 1.0" style spacing after an operator: keep reading
                    if (!token.empty() && (token.back() == '>' || token.back() == '<' || token.back() == '=' ||
                                           token.back() == '^' || token.back() == '~'))
                        continue;
                    if (!token.empty() && !flush())
                        return std::nullopt;
                    continue;
                }
                token += c;
            }
            if (!token.empty() && !flush())
                return std::nullopt;
            bool anyPre = false;
            for (auto const& c : comparators) {
                if (!Test(c, version))
                    return false;
                if (!c.version.pre.empty() && c.version.major == version.major && c.version.minor == version.minor &&
                    c.version.patch == version.patch)
                    anyPre = true;
            }
            // Pre-releases only match when a comparator names the same core version.
            if (!version.pre.empty() && !anyPre)
                return false;
            return true;
        }
    }

    std::optional<Version> Parse(std::string_view text) {
        auto p = ParsePartial(text);
        if (!p || p->parts == 0)
            return std::nullopt;
        return p->version;
    }

    int Compare(Version const& a, Version const& b) {
        if (a.major != b.major)
            return a.major < b.major ? -1 : 1;
        if (a.minor != b.minor)
            return a.minor < b.minor ? -1 : 1;
        if (a.patch != b.patch)
            return a.patch < b.patch ? -1 : 1;
        if (a.pre == b.pre)
            return 0;
        if (a.pre.empty())
            return 1;
        if (b.pre.empty())
            return -1;
        return a.pre < b.pre ? -1 : 1;
    }

    bool Satisfies(Version const& version, std::string_view range) {
        range = Trim(range);
        if (range.empty())
            return version.pre.empty();
        size_t pos = 0;
        while (pos <= range.size()) {
            auto bar = range.find("||", pos);
            auto set = range.substr(pos, bar == std::string_view::npos ? std::string_view::npos : bar - pos);
            auto result = MatchSet(version, set);
            if (result && *result)
                return true;
            if (bar == std::string_view::npos)
                break;
            pos = bar + 2;
        }
        return false;
    }

    bool Satisfies(std::string_view version, std::string_view range) {
        auto v = Parse(version);
        return v && Satisfies(*v, range);
    }
}
