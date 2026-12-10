// Host-side tests for the remote module's pure parts: path/host safety,
// semver, protocol parsing, command whitelist, state persistence, zip and
// qmod install/uninstall (with a fake game folder). Run: sh tests/run.sh

#include "Remote/Protocol.hpp"
#include "Remote/QMod.hpp"
#include "Remote/Safety.hpp"
#include "Remote/Semver.hpp"
#include "Remote/State.hpp"
#include "Remote/Zip.hpp"

#include "zip/src/zip.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unistd.h>

using namespace QuestSaber::Remote;
namespace fs = std::filesystem;

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                      \
    do {                                                                 \
        checks++;                                                        \
        if (!(cond)) {                                                   \
            failures++;                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                \
    } while (0)

#define CHECK_EQ(a, b)                                                                                        \
    do {                                                                                                      \
        checks++;                                                                                             \
        std::string _a = (a);                                                                                 \
        std::string _b = (b);                                                                                 \
        if (!(_a == _b)) {                                                                                    \
            failures++;                                                                                       \
            std::printf("FAIL %s:%d: %s == %s\n  got:      [%s]\n  expected: [%s]\n", __FILE__, __LINE__, #a, #b, \
                        _a.c_str(), _b.c_str());                                                              \
        }                                                                                                     \
    } while (0)

static void WriteText(fs::path const& p, std::string const& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

static void MakeZip(std::string const& path, std::map<std::string, std::string> const& files) {
    zip_t* z = zip_open(path.c_str(), ZIP_DEFAULT_COMPRESSION_LEVEL, 'w');
    for (auto const& [name, data] : files) {
        zip_entry_open(z, name.c_str());
        zip_entry_write(z, data.data(), data.size());
        zip_entry_close(z);
    }
    zip_close(z);
}

static void TestSafety(std::string const& root) {
    CHECK_EQ(*NormalizeAbsolute("/a/./b//c/"), "/a/b/c");
    CHECK(!NormalizeAbsolute("/a/../b"));
    CHECK(!NormalizeAbsolute("a/b"));
    CHECK(IsInside("/a/b", "/a"));
    CHECK(IsInside("/a", "/a/"));
    CHECK(!IsInside("/ab", "/a"));

    std::string error;
    auto r = ResolveDeletePath("Mods/CustomModels/Sabers/x.whacker", &error);
    CHECK(r && *r == root + "/Mods/CustomModels/Sabers/x.whacker");
    r = ResolveDeletePath(root + "/Mods/SongCore/CustomLevels/abc (Song - Me)", &error);
    CHECK(r.has_value());
    CHECK(!ResolveDeletePath("/sdcard/Android/data/x", &error));
    CHECK(!ResolveDeletePath("Mods/../../etc/passwd", &error));
    CHECK(!ResolveDeletePath("Mods/SongCore/CustomLevels", &error));
    CHECK(!ResolveDeletePath("Mods/CustomModels/", &error));
    CHECK(!ResolveDeletePath("Modloader/mods/libfoo.so", &error));
    CHECK(!ResolveDeletePath("Configs/questsaber-remote.json", &error));
    CHECK(!ResolveDeletePath("", &error));
    CHECK(!ResolveDeletePath(root, &error));
    // a symlinked folder that points outside is refused
    fs::create_directories(root + "/Mods");
    std::error_code ec;
    fs::create_directory_symlink("/tmp", root + "/Mods/escape", ec);
    CHECK(!ResolveDeletePath("Mods/escape/somefile", &error));

    CHECK_EQ(SafeFileName("../..\\evil/name?.whacker"), "evilname.whacker");
    CHECK_EQ(SafeFileName("  .hidden.  "), "hidden");
    CHECK_EQ(SafeFileName(std::string(200, 'a') + ".box").size() <= 120 ? "ok" : "long", "ok");
    CHECK(SafeFileName(std::string(200, 'a') + ".box").ends_with(".box"));
    CHECK_EQ(NumberedName("x.whacker", 2), "x (2).whacker");
    CHECK_EQ(NumberedName("noext", 3), "noext (3)");

    CHECK_EQ(HttpsHost("https://User@CDN.BeatSaver.com:443/x").value_or(""), "cdn.beatsaver.com");
    CHECK(!HttpsHost("http://questsaber.com/"));
    // redirect targets with raw spaces (download_model.php does this) must become valid URLs
    CHECK_EQ(EscapeUrl("https://questsaber.com/sabers/100481/Download/JCKIE - GalaxyFlick.whacker"),
             std::string("https://questsaber.com/sabers/100481/Download/JCKIE%20-%20GalaxyFlick.whacker"));
    CHECK_EQ(EscapeUrl("https://x.com/a%20b/R\xC3\xA9\"<>{}|^`\\?q=1&r=2#f"),
             std::string("https://x.com/a%20b/R%C3%A9%22%3C%3E%7B%7D%7C%5E%60%5C?q=1&r=2#f"));
    CHECK_EQ(EscapeUrl("https://x.com/it's(1)"), std::string("https://x.com/it's(1)"));
    CHECK_EQ(ResolveRedirect("https://a.com/x/y.php?q=1", "https://b.com/z"), std::string("https://b.com/z"));
    CHECK_EQ(ResolveRedirect("https://a.com/x/y.php?q=1", "//b.com/z"), std::string("https://b.com/z"));
    CHECK_EQ(ResolveRedirect("https://a.com/x/y.php?q=1", "/sabers/1/a%20b.whacker"), std::string("https://a.com/sabers/1/a%20b.whacker"));
    CHECK_EQ(ResolveRedirect("https://a.com/x/y.php?q=/1", "f.box"), std::string("https://a.com/x/f.box"));
    CHECK_EQ(ResolveRedirect("https://a.com", "f.box"), std::string("https://a.com/f.box"));
    CHECK_EQ(ResolveRedirect("nonsense", "f.box"), std::string(""));
    CHECK(IsUrlAllowed("https://questsaber.com/assets/php/api/x.php"));
    CHECK(IsUrlAllowed("https://r2cdn.beatsaver.com/abc.zip"));
    CHECK(IsUrlAllowed("https://github.com/a/b/releases/download/v1/x.qmod"));
    CHECK(IsUrlAllowed("https://objects.githubusercontent.com/x"));
    CHECK(!IsUrlAllowed("https://evilbeatsaver.com/x"));
    CHECK(!IsUrlAllowed("https://questsaber.com.evil.net/x"));
    CHECK(!IsUrlAllowed("https://example.com/x"));
    CHECK(!IsUrlAllowed("http://github.com/x"));

    CHECK_EQ(CleanMessage("line1\nline2\t  x"), "line1 line2 x");
    CHECK(CleanMessage(std::string(500, 'x')).size() == 300);
    CHECK_EQ(MaskCode("6VJSAH"), "****AH");
}

static void TestSemver() {
    CHECK(Semver::Satisfies("1.2.3", "^1.2.0"));
    CHECK(!Semver::Satisfies("2.0.0", "^1.2.0"));
    CHECK(Semver::Satisfies("0.1.9", "^0.1.6"));
    CHECK(!Semver::Satisfies("0.2.0", "^0.1.6"));
    CHECK(Semver::Satisfies("0.0.3", "^0.0.3"));
    CHECK(!Semver::Satisfies("0.0.4", "^0.0.3"));
    CHECK(Semver::Satisfies("1.2.9", "~1.2.3"));
    CHECK(!Semver::Satisfies("1.3.0", "~1.2.3"));
    CHECK(Semver::Satisfies("1.5.0", ">=1.0.0, <2.0.0"));
    CHECK(Semver::Satisfies("1.5.0", ">=1.0.0 <2.0.0"));
    CHECK(!Semver::Satisfies("2.0.0", ">=1.0.0, <2.0.0"));
    CHECK(Semver::Satisfies("4008.3.1", "4008.*"));
    CHECK(Semver::Satisfies("0.18.3", "=0.18.3"));
    CHECK(!Semver::Satisfies("0.18.4", "=0.18.3"));
    CHECK(Semver::Satisfies("1.2.3", "1.2.3"));  // bare = caret
    CHECK(Semver::Satisfies("1.9.0", "1.2.3"));
    CHECK(Semver::Satisfies("3.0.0", "^1.0.0 || ^3.0.0"));
    CHECK(Semver::Satisfies("9.9.9", "*"));
    CHECK(!Semver::Satisfies("1.2.3-beta", "^1.2.0"));
    CHECK(Semver::Satisfies("1.2.3-beta", ">=1.2.3-alpha"));
    CHECK(!Semver::Satisfies("1.0.0", "garbage"));
    CHECK(Semver::Compare(*Semver::Parse("1.10.0"), *Semver::Parse("1.9.9")) > 0);
    CHECK(Semver::Compare(*Semver::Parse("1.0.0-rc1"), *Semver::Parse("1.0.0")) < 0);
}

static void TestProtocol() {
    auto code = ParsePairingRegister(R"({"success":true,"code":"6VJSAH","expires_at":"2026-12-08T19:50:48+00:00"})", 0);
    CHECK(code && code->code == "6VJSAH" && code->expiresAt == 1796759448);
    code = ParsePairingRegister(R"({"data":{"pairing_code":"AB12CD","expires_in":600}})", 1000);
    CHECK(code && code->code == "AB12CD" && code->expiresAt == 1600);
    CHECK(!ParsePairingRegister(R"({"error":"x"})", 0));
    CHECK(!ParsePairingRegister(R"({"code":"<script>"})", 0));

    auto status = ParsePairingStatus(R"({"connected":false,"code_claimed":false})");
    CHECK(status && !status->connected && !status->claimed && status->accounts.empty());
    status = ParsePairingStatus(R"({"connected":true,"accounts":[{"username":"Nova"},"Alex",{"name":"Nova"}]})");
    CHECK(status && status->connected && status->accounts.size() == 2);
    status = ParsePairingStatus(R"({"connected":1,"username":"Solo"})");
    CHECK(status && status->connected && status->accounts.size() == 1 && status->accounts[0] == "Solo");

    auto tasks = ParseTasks(R"({"tasks":[{"id":"7","command":"install saber 12","payload":{"name":"A"},"created_at":"2026-01-02"},
                                          {"task_id":5,"command":"install song 1a2b","priority":5},
                                          {"id":9},{"command":"no id"}]})");
    CHECK(tasks && tasks->size() == 2);
    CHECK(tasks && (*tasks)[0].id == 5 && (*tasks)[1].id == 7 && (*tasks)[1].payload == R"({"name":"A"})");
    tasks = ParseTasks(R"([{"id":1,"command":"x"}])");
    CHECK(tasks && tasks->size() == 1);
    tasks = ParseTasks(R"({"success":true,"tasks":[]})");
    CHECK(tasks && tasks->empty());
    tasks = ParseTasks(R"({"success":true})");
    CHECK(tasks && tasks->empty());
    CHECK(!ParseTasks(R"({"error":"Unknown headset. Please re-pair your headset."})"));
    CHECK(!ParseTasks("<html>"));
    CHECK_EQ(ServerError(R"({"error":"Unknown headset. Please re-pair your headset."})"), "Unknown headset. Please re-pair your headset.");

    CHECK_EQ(CompletionJson("ab", 12, true, ""), R"({"device_uid":"ab","task_id":12,"success":true,"error_message":null})");
    CHECK_EQ(CompletionJson("ab", 12, false, "bad \"x\"\n"), R"({"device_uid":"ab","task_id":12,"success":false,"error_message":"bad \"x\""})");
    CHECK_EQ(FormEncode("a b&c=d"), "a+b%26c%3Dd");
    CHECK_EQ(ParseContentDisposition(R"(attachment; filename="SC-Orixiel.whacker")"), "SC-Orixiel.whacker");
    CHECK_EQ(ParseContentDisposition("attachment; filename*=UTF-8''Neon%20Blade.whacker; filename=x"), "Neon Blade.whacker");
    CHECK_EQ(ParseContentDisposition("inline"), "");

    auto map = ParseBeatSaverMap(R"({"id":"1a2b","name":"X","metadata":{"songName":"Song/Name","levelAuthorName":"Me"},
        "versions":[{"downloadURL":"https://r2cdn.beatsaver.com/abc.zip"},{"downloadURL":"old"}]})");
    CHECK(map && map->downloadUrl == "https://r2cdn.beatsaver.com/abc.zip");
    CHECK_EQ(SongFolderName(*map), "1a2b (SongName - Me)");
    CHECK(!ParseBeatSaverMap(R"({"error":"Not Found"})"));
    auto playlist = ParsePlaylist(R"({"playlistTitle":"Best","songs":[{"key":"1A2B"},{"hash":"0123456789abcdef0123456789abcdef01234567"},{"key":"../x"}]})");
    CHECK(playlist && playlist->title == "Best" && playlist->songs.size() == 2 && playlist->songs[0].key == "1a2b");
    CHECK(!ParsePlaylist("<html>"));
    CHECK(ParseIsoTime("2026-12-08 19:50:48").value_or(0) == 1796759448);
    CHECK(ParseIsoTime("2026-12-08T21:50:48+02:00").value_or(0) == 1796759448);
}

static void TestCommands() {
    auto ok = [](char const* c, char const* p = "") { return std::holds_alternative<Command>(ParseCommand(c, p)); };
    auto get = [](char const* c, char const* p = "") { return std::get<Command>(ParseCommand(c, p)); };
    CHECK(ok("install saber 100476"));
    CHECK(get("Install Wall 12").model == ModelKind::Box);
    CHECK(get("install cyoob 12").model == ModelKind::Cyoob);
    CHECK(get("install box 12").kind == CommandKind::InstallModel);
    CHECK(!ok("install saber ../x"));
    CHECK(get("install song 1A2B").argument == "1a2b");
    CHECK(!ok("install song zz"));
    CHECK(ok("install playlist 123"));
    CHECK(ok("install playlist https://questsaber.com/p.bplist"));
    CHECK(get("install playlist", R"({"url":"https://beatsaver.com/x.bplist"})").argument == "https://beatsaver.com/x.bplist");
    CHECK(ok("install qmod https://github.com/a/b/x.qmod"));
    CHECK(!ok("install qmod http://github.com/a/b/x.qmod"));
    CHECK(get("uninstall qmod", R"({"mod_id":"noodleextensions"})").argument == "noodleextensions");
    CHECK(!ok("uninstall qmod a/b"));
    CHECK(get("delete file Mods/CustomModels/Sabers/a b.whacker").argument == "Mods/CustomModels/Sabers/a b.whacker");
    CHECK(ok("delete model 55"));
    CHECK(!ok("rm -rf /"));
    CHECK(!ok("install apk https://x"));
    CHECK(std::get<std::string>(ParseCommand("format sdcard", "")).starts_with("Unsupported command"));
    auto p = ParsePayload(R"({"target_name":"Cool.whacker","title":"T","download_missing":true})");
    CHECK(p.targetName == "Cool.whacker" && p.title == "T" && p.downloadMissing);
    CHECK(ParsePayload(R"({})").downloadMissing);                           // songs by default
    CHECK(!ParsePayload(R"({"download_missing":false})").downloadMissing);  // unless explicitly off
    CHECK(ParsePayload("https://questsaber.com/x").url == "https://questsaber.com/x");
    CHECK_EQ(get("install saber 5", R"({"name":"Neon"})").Describe(), "Saber \"Neon\"");
}

static void TestState(std::string const& dir) {
    std::string path = dir + "/Configs/questsaber-remote.json";
    auto state = LoadState(path);
    CHECK(state.deviceUid.size() == 32);
    auto uid = state.deviceUid;
    CHECK(LoadState(path).deviceUid == uid);  // never regenerated
    for (int i = 1; i <= 600; i++)
        state.RecordDone({i, i % 2 == 0, i % 2 ? "err" : "", "t", 100});
    CHECK(state.done.size() == RemoteState::MaxDone);
    CHECK(state.FindDone(600) && state.FindDone(600)->ok);
    CHECK(!state.FindDone(50));
    CHECK(state.outbox.size() == 600);
    state.RemoveFromOutbox(3);
    CHECK(state.outbox.size() == 599);
    state.modelIndex[ModelIndexKey("saber", "1")] = "/x/y.whacker";
    state.mods["noodle"] = {"QuestSaber", 42};
    CHECK(SaveState(path, state));
    auto loaded = LoadState(path);
    CHECK(loaded.deviceUid == uid && loaded.done.size() == 500 && loaded.outbox.size() == 599);
    CHECK(loaded.modelIndex["saber:1"] == "/x/y.whacker" && loaded.mods["noodle"].installedTimestamp == 42);
    CHECK(!fs::exists(path + ".tmp"));

    // inbox: fetched tasks are kept until done, in server order, without duplicates
    RemoteState box;
    box.deviceUid = uid;
    CHECK(box.AddToInbox({{12, "install saber 1", "", 5}, {11, "install song ab", "", 5}, {13, "delete model 2", "", 1}}));
    CHECK(box.inbox.size() == 3 && box.inbox[0].id == 13 && box.inbox[1].id == 11 && box.inbox[2].id == 12);
    CHECK(!box.AddToInbox({{12, "install saber 1", "", 5}}));
    box.RecordDone({11, true, "", "Song ab", 1});
    CHECK(box.inbox.size() == 2 && !box.AddToInbox({{11, "install song ab", "", 5}}));
    CHECK(SaveState(path, box));
    auto boxLoaded = LoadState(path);
    CHECK(boxLoaded.inbox.size() == 2 && boxLoaded.inbox[0].id == 13 && boxLoaded.inbox[1].command == "install saber 1");
    // corrupt file: uid is salvaged, corrupt copy kept
    WriteText(path, "{\"device_uid\":\"" + uid + "\", broken");
    CHECK(LoadState(path).deviceUid == uid);
    CHECK(fs::exists(path + ".bad"));
}

static void TestZip(std::string const& dir) {
    std::string zipPath = dir + "/a.zip";
    MakeZip(zipPath, {{"Info.dat", "{}"}, {"song.egg", "abc"}, {"sub/cover.jpg", "x"}});
    auto entries = Zip::List(zipPath);
    CHECK(entries && entries->size() == 3);
    CHECK(Zip::ReadEntry(zipPath, "Info.dat").value_or("") == "{}");
    fs::create_directories(dir + "/out");
    auto r = Zip::ExtractAll(zipPath, dir + "/out", {});
    CHECK(r.ok && r.files.size() == 3 && fs::exists(dir + "/out/sub/cover.jpg"));

    std::string evil = dir + "/evil.zip";
    MakeZip(evil, {{"ok.txt", "1"}, {"../../escape.txt", "2"}});
    fs::create_directories(dir + "/out2");
    r = Zip::ExtractAll(evil, dir + "/out2", {});
    CHECK(!r.ok && !fs::exists(dir + "/out2/ok.txt") && !fs::exists(dir + "/escape.txt"));
    CHECK(!Zip::SafeEntryPath("/etc/passwd") && !Zip::SafeEntryPath("a/../../b") && !Zip::SafeEntryPath("C:x"));
    CHECK_EQ(Zip::SafeEntryPath("a\\b/./c").value_or(""), "a/b/c");

    r = Zip::ExtractAll(zipPath, dir + "/out3", {1, 100});
    CHECK(!r.ok);
    r = Zip::ExtractAll(zipPath, dir + "/out3", {1000, 2});
    CHECK(!r.ok);

    std::string nested = dir + "/nested.zip";
    MakeZip(nested, {{"Song/Info.dat", "{}"}, {"Song/x.egg", "1"}});
    auto top = Zip::CommonTopFolder(*Zip::List(nested));
    CHECK_EQ(top, "Song/");
    fs::create_directories(dir + "/out4");
    r = Zip::ExtractAll(nested, dir + "/out4", {}, top);
    CHECK(r.ok && fs::exists(dir + "/out4/Info.dat"));
    CHECK(!Zip::List(dir + "/Configs/questsaber-remote.json"));
}

static std::string ModJson(std::string const& id, std::string const& version, std::string const& extra = "") {
    return R"({"_QPVersion":"0.1.2","id":")" + id + R"(","name":")" + id + R"(","author":"t","version":")" + version +
           R"(","packageVersion":"1.40.8_7379","lateModFiles":["lib)" + id + R"(.so"],"libraryFiles":["libshared.so"])" + extra + "}";
}

static void TestQMod(std::string const& root) {
    std::string tmp = root + "/Mods/QuestSaber/tmp/";
    fs::create_directories(tmp);
    std::string base = tmp + "base.qmod";
    MakeZip(base, {{"mod.json", ModJson("basemod", "1.0.0")}, {"libbasemod.so", "B1"}, {"libshared.so", "S"}});
    std::string top = tmp + "top.qmod";
    MakeZip(top, {{"mod.json", ModJson("topmod", "2.0.0",
                                       R"(,"dependencies":[{"id":"basemod","version":"^1.0.0","downloadIfMissing":"https://github.com/x/base.qmod"}],
                                          "fileCopies":[{"name":"extra.txt","destination":")" + root + R"(/Mods/TopMod/extra.txt"}])")},
                  {"libtopmod.so", "T"}, {"libshared.so", "S"}, {"extra.txt", "E"}});

    int downloads = 0;
    QMod::Downloader download = [&](std::string const& url, std::string const& dest) -> std::string {
        downloads++;
        if (url != "https://github.com/x/base.qmod")
            return "404";
        fs::copy_file(base, dest, fs::copy_options::overwrite_existing);
        return {};
    };

    QMod::Manager manager("1.40.8_7379", "modeldownloader");
    manager.Load();
    auto r = manager.InstallFile(top, download, tmp);
    CHECK(r.ok && r.changed && downloads == 1);
    CHECK(fs::exists(root + "/Modloader/mods/libtopmod.so") && fs::exists(root + "/Modloader/mods/libbasemod.so"));
    CHECK(fs::exists(root + "/Modloader/libs/libshared.so") && fs::exists(root + "/Mods/TopMod/extra.txt"));
    CHECK(fs::exists(root + "/Packages/1.40.8_7379/topmod_v2.0.0/mod.json"));
    CHECK(fs::exists(root + "/Packages/1.40.8_7379/basemod_v1.0.0/mod.json"));

    // reload from disk: both installed
    QMod::Manager reloaded("1.40.8_7379", "modeldownloader");
    reloaded.Load();
    CHECK(reloaded.Find("topmod") && reloaded.Find("topmod")->installed && reloaded.Find("basemod")->installed);
    CHECK(reloaded.IsDependencyOfInstalled("basemod"));

    // same version again: success, no change
    r = reloaded.InstallFile(top, download, tmp);
    CHECK(r.ok && !r.changed);

    // protections
    CHECK(!reloaded.Uninstall("basemod").ok);  // still needed by topmod
    CHECK(!reloaded.Uninstall("modeldownloader").ok);
    CHECK(!reloaded.Uninstall("songcore").ok);
    CHECK(!reloaded.Uninstall("nope").ok);

    r = reloaded.Uninstall("topmod");
    CHECK(r.ok && r.changed);
    CHECK(!fs::exists(root + "/Modloader/mods/libtopmod.so") && !fs::exists(root + "/Mods/TopMod/extra.txt"));
    CHECK(fs::exists(root + "/Modloader/libs/libshared.so"));  // basemod still uses it
    r = reloaded.Uninstall("basemod");
    CHECK(r.ok && !fs::exists(root + "/Modloader/libs/libshared.so"));

    // wrong game version
    std::string old = tmp + "old.qmod";
    MakeZip(old, {{"mod.json", R"({"id":"oldmod","version":"1.0.0","packageVersion":"1.37.0_9064817954"})"}});
    r = reloaded.InstallFile(old, download, tmp);
    CHECK(!r.ok && r.error.find("1.37.0") != std::string::npos);

    // file copy outside the game folder is refused
    std::string bad = tmp + "bad.qmod";
    MakeZip(bad, {{"mod.json", R"({"id":"badmod","version":"1.0.0","fileCopies":[{"name":"x","destination":"/sdcard/x"}]})"}, {"x", "1"}});
    r = reloaded.InstallFile(bad, download, tmp);
    CHECK(!r.ok);

    // missing dependency without link
    std::string orphan = tmp + "orphan.qmod";
    MakeZip(orphan, {{"mod.json", R"({"id":"orphan","version":"1.0.0","dependencies":[{"id":"ghost","version":"^1.0.0"}]})"}});
    r = reloaded.InstallFile(orphan, download, tmp);
    CHECK(!r.ok && r.error.find("ghost") != std::string::npos);

    // not a zip
    WriteText(tmp + "html.qmod", "<html>");
    CHECK(!reloaded.InstallFile(tmp + "html.qmod", download, tmp).ok);

    reloaded.InstallFile(top, download, tmp);
    auto json = QMod::ModStateJson(reloaded, {{"topmod", {"QuestSaber", 7}}});
    CHECK(json.find(R"("id":"topmod")") != std::string::npos && json.find(R"("installedBy":"QuestSaber")") != std::string::npos);
    CHECK(json.find(R"("isDependency":true)") != std::string::npos);
}

int main() {
    char pattern[] = "/tmp/remote-test-XXXXXX";
    std::string dir = mkdtemp(pattern);
    std::string root = dir + "/com.beatgames.beatsaber";
    fs::create_directories(root);
    Paths::SetGameRootForTests(root);

    TestSafety(root);
    TestSemver();
    TestProtocol();
    TestCommands();
    TestState(root);
    TestZip(dir);
    TestQMod(root);

    fs::remove_all(dir);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
