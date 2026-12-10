// Host-side tests for the Unity-independent core (no headset needed).
// Run: sh tests/run.sh

#include "Core/ImageDecode.hpp"
#include "Core/Model.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

using namespace ModelDownloader;

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                                                        \
    do {                                                                                                      \
        checks++;                                                                                             \
        auto _a = (a);                                                                                        \
        auto _b = (b);                                                                                        \
        if (!(_a == _b)) {                                                                                    \
            failures++;                                                                                       \
            std::printf("FAIL %s:%d: %s == %s\n  got:      [%s]\n  expected: [%s]\n", __FILE__, __LINE__, #a, #b, \
                        std::string(_a).c_str(), std::string(_b).c_str());                                    \
        }                                                                                                     \
    } while (0)

// The example from the QuestSaber API description, plus edge cases.
static char const* sampleList = R"JSON([
  {
    "saber_id": "100476",
    "saber_name": "SC-Orixiel",
    "saber_creator": "123456789012345678",
    "creator_name": null,
    "creator_avatar": null,
    "saber_image": "sabers/100476/original.webp",
    "thumb": "/thumbs/w400/sabers/100476/original.webp.webp",
    "anim": false,
    "saber_filename": "SC-Orixiel.whacker",
    "download_url": "sabers/100476/Download/SC-Orixiel.whacker",
    "has_alt": true,
    "alt_download": "sabers/100476/Download2/SC-Orixiel (No Star).whacker",
    "tags": "Bloom, Particles",
    "downloads": 4237,
    "likes": 0,
    "dislikes": 0,
    "date": "2026-02-26 13:26:37"
  },
  {
    "saber_id": "100019",
    "saber_name": "Starred Fresnel",
    "saber_creator": "708557187504668724",
    "creator_name": "Jackie",
    "creator_avatar": null,
    "saber_image": "sabers/100019/original.gif",
    "thumb": "/thumbs/w400/sabers/100019/original.gif.webp",
    "anim": true,
    "saber_filename": "../../evil/Starred Fresnel.whacker",
    "download_url": "sabers/100019/Download/Starred Fresnel.whacker",
    "has_alt": false,
    "alt_download": null,
    "tags": "",
    "downloads": 9000,
    "likes": 7,
    "dislikes": 1,
    "date": "2025-05-15 12:30:50"
  },
  { "saber_id": "abc", "saber_name": "bad id, skipped" },
  { "saber_name": "no id, skipped" },
  42,
  {
    "saber_id": 100500,
    "saber_name": "",
    "saber_creator": "1",
    "saber_image": "sabers/100500/original.png",
    "saber_filename": "",
    "download_url": "sabers/100500/Download/x.whacker",
    "has_alt": true,
    "alt_download": null,
    "tags": " Fresnel ,,Custom colors ",
    "downloads": "12",
    "likes": 3,
    "date": "2026-02-26 13:26:37"
  }
])JSON";

static void TestParsing() {
    std::string error;
    auto list = ParseModelList(sampleList, &error);
    CHECK(list.has_value());
    if (!list)
        return;
    CHECK_EQ(std::to_string(list->size()), std::string("3"));
    auto const& a = (*list)[0];
    CHECK_EQ(a.id, std::string("100476"));
    CHECK_EQ(a.name, std::string("SC-Orixiel"));
    CHECK_EQ(a.creatorId, std::string("123456789012345678"));
    CHECK(a.creatorName.empty());
    CHECK(a.hasAlt);
    CHECK_EQ(a.altDownloadPath, std::string("sabers/100476/Download2/SC-Orixiel (No Star).whacker"));
    CHECK_EQ(std::to_string(a.tags.size()), std::string("2"));
    CHECK_EQ(a.tags[1], std::string("Particles"));
    CHECK(a.downloads == 4237);
    CHECK(!a.animated);

    auto const& b = (*list)[1];
    CHECK(b.animated);
    CHECK(!b.hasAlt);
    CHECK(b.tags.empty());
    CHECK_EQ(b.creatorName, std::string("Jackie"));

    auto const& c = (*list)[2];
    CHECK_EQ(c.id, std::string("100500"));  // numeric id accepted
    CHECK(!c.hasAlt);                       // has_alt without a path is ignored
    CHECK(c.downloads == 12);               // numeric string accepted
    CHECK_EQ(c.name, std::string("Model 100500"));
    CHECK_EQ(JoinTags(c.tags), std::string("Fresnel, Custom colors"));

    // empty list and invalid documents
    auto empty = ParseModelList("[]");
    CHECK(empty.has_value() && empty->empty());
    CHECK(!ParseModelList("{\"error\":\"x\"}", &error).has_value());
    CHECK(!ParseModelList("<html>502</html>", &error).has_value());
    CHECK(!ParseModelList("", &error).has_value());
}

static void TestCreator() {
    auto c = ParseCreator(R"({"id":"1","username":"thecat","global_name":"Jackie","avatar":{"link":"https://cdn.example/a"}})");
    CHECK(c.has_value());
    CHECK_EQ(c->name, std::string("Jackie"));
    CHECK_EQ(c->avatar, std::string("https://cdn.example/a"));
    auto u = ParseCreator(R"({"username":"thecat","global_name":null,"avatar":null})");
    CHECK(u.has_value());
    CHECK_EQ(u->name, std::string("thecat"));
    CHECK(!ParseCreator(R"({"error":"not found"})").has_value());
    CHECK(!ParseCreator("nope").has_value());

    Model m;
    CHECK_EQ(CreatorDisplayName(m, std::nullopt), std::string("Unknown creator"));
    CHECK_EQ(CreatorDisplayName(m, c), std::string("Jackie"));
    m.creatorName = "Listed";
    CHECK_EQ(CreatorDisplayName(m, c), std::string("Listed"));
}

static void TestUrls() {
    auto list = ParseModelList(sampleList);
    auto const& a = (*list)[0];
    CHECK_EQ(ListUrl(ModelType::Note), std::string("https://questsaber.com/getcyoobs.php"));
    CHECK_EQ(ListUrl(ModelType::Wall), std::string("https://questsaber.com/getboxes.php"));
    CHECK_EQ(ThumbnailUrl(a, 200), std::string("https://questsaber.com/thumbs/w200/sabers/100476/original.webp.webp"));
    CHECK_EQ(ThumbnailUrl(a, 400), std::string("https://questsaber.com/thumbs/w400/sabers/100476/original.webp.webp"));
    CHECK_EQ(OriginalImageUrl(a), std::string("https://questsaber.com/sabers/100476/original.webp"));
    CHECK_EQ(DownloadUrl(a, ModelType::Saber),
             std::string("https://questsaber.com/assets/php/api/download_model.php?saber_id=100476&type=saber"));
    CHECK_EQ(DownloadUrl(a, ModelType::Note).substr(DownloadUrl(a, ModelType::Note).size() - 10), std::string("type=cyoob"));
    CHECK_EQ(AltDownloadUrl(a), std::string("https://questsaber.com/sabers/100476/Download2/SC-Orixiel%20%28No%20Star%29.whacker"));
    CHECK_EQ(AltDownloadUrl((*list)[1]), std::string(""));
    CHECK_EQ(SiteUrl(a, ModelType::Wall), std::string("https://questsaber.com/boxes/100476/"));
    CHECK_EQ(CreatorUrl("123"), std::string("https://api.questsaber.com/v1/user/123"));
    CHECK_EQ(EncodePath("/a b/c&d/e%f"), std::string("a%20b/c%26d/e%25f"));
}

static void TestFileNames() {
    auto const w = std::string_view(".whacker");
    CHECK_EQ(SanitizeFileName("SC-Orixiel.whacker", w), std::string("SC-Orixiel.whacker"));
    CHECK_EQ(SanitizeFileName("SC-Orixiel (No Star).whacker", w), std::string("SC-Orixiel (No Star).whacker"));
    CHECK_EQ(SanitizeFileName("../../etc/passwd", w), std::string("passwd.whacker"));
    CHECK_EQ(SanitizeFileName("..\\..\\x.whacker", w), std::string("x.whacker"));
    CHECK_EQ(SanitizeFileName("/sdcard/Android/evil.whacker", w), std::string("evil.whacker"));
    CHECK_EQ(SanitizeFileName("a..b.whacker", w), std::string("ab.whacker"));
    CHECK_EQ(SanitizeFileName("....whacker", w), std::string("whacker.whacker"));  // dots stripped, extension enforced
    CHECK_EQ(SanitizeFileName("..", w), std::string(""));
    CHECK_EQ(SanitizeFileName("", w), std::string(""));
    CHECK_EQ(SanitizeFileName(".hidden.whacker", w), std::string("hidden.whacker"));
    CHECK_EQ(SanitizeFileName("name.zip", w), std::string("name.zip.whacker"));
    CHECK_EQ(SanitizeFileName("UPPER.WHACKER", w), std::string("UPPER.WHACKER"));
    CHECK_EQ(SanitizeFileName("a\nb\x01:c?.whacker", w), std::string("abc.whacker"));
    CHECK_EQ(SanitizeFileName("trailing.", w), std::string("trailing.whacker"));
    CHECK(SanitizeFileName(std::string(500, 'x') + ".whacker", w).size() == 200);
    CHECK(SanitizeFileName(std::string(500, 'x'), w).ends_with(".whacker"));

    auto list = ParseModelList(sampleList);
    auto const& a = (*list)[0];
    CHECK_EQ(MainFileName(a, ModelType::Saber), std::string("SC-Orixiel.whacker"));
    CHECK_EQ(AltFileName(a, ModelType::Saber), std::string("SC-Orixiel (No Star).whacker"));
    CHECK_EQ(MainFileName((*list)[1], ModelType::Saber), std::string("Starred Fresnel.whacker"));
    CHECK_EQ(AltFileName((*list)[1], ModelType::Saber), std::string(""));
    // empty saber_filename falls back to the download path's basename
    CHECK_EQ(MainFileName((*list)[2], ModelType::Saber), std::string("x.whacker"));

    Model bare;
    bare.id = "5";
    CHECK_EQ(MainFileName(bare, ModelType::Wall), std::string("5.box"));
    // alt with the same name as the main file never overwrites it
    Model same;
    same.id = "6";
    same.fileName = "A.cyoob";
    same.hasAlt = true;
    same.altDownloadPath = "cyoobs/6/Download2/A.cyoob";
    CHECK_EQ(AltFileName(same, ModelType::Note), std::string("A (alt).cyoob"));
}

static void TestFilterSort() {
    auto list = *ParseModelList(sampleList);
    auto noName = [](size_t) { return std::string_view(); };

    auto all = FilterAndSort(list, "", SortOrder::Newest, noName);
    CHECK(all.size() == 3);
    // same date: higher id first
    CHECK_EQ(list[all[0]].id, std::string("100500"));
    CHECK_EQ(list[all[1]].id, std::string("100476"));
    CHECK_EQ(list[all[2]].id, std::string("100019"));

    auto dl = FilterAndSort(list, "", SortOrder::MostDownloaded, noName);
    CHECK_EQ(list[dl[0]].id, std::string("100019"));
    auto liked = FilterAndSort(list, "", SortOrder::MostLiked, noName);
    CHECK_EQ(list[liked[0]].id, std::string("100019"));
    CHECK_EQ(list[liked[1]].id, std::string("100500"));

    CHECK(FilterAndSort(list, "orix", SortOrder::Newest, noName).size() == 1);
    CHECK(FilterAndSort(list, "BLOOM", SortOrder::Newest, noName).size() == 1);  // tag, case-insensitive
    CHECK(FilterAndSort(list, "fresnel", SortOrder::Newest, noName).size() == 2);  // name + tag
    CHECK(FilterAndSort(list, "fresnel colors", SortOrder::Newest, noName).size() == 1);  // every word must match
    CHECK(FilterAndSort(list, "nothing-matches", SortOrder::Newest, noName).empty());
    CHECK(FilterAndSort(list, "   ", SortOrder::Newest, noName).size() == 3);
    // creator names come from the resolver
    auto names = [&](size_t i) { return list[i].id == "100476" ? std::string_view("Orion") : std::string_view(); };
    CHECK(FilterAndSort(list, "orion", SortOrder::Newest, names).size() == 1);

    CHECK(SortOrderFromName("Most liked") == SortOrder::MostLiked);
    CHECK(SortOrderFromName("garbage") == SortOrder::Newest);
    CHECK_EQ(FormatCount(4237), std::string("4.2k"));
    CHECK_EQ(FormatCount(999), std::string("999"));
    CHECK_EQ(FormatCount(25000), std::string("25k"));
    CHECK_EQ(NoParse("<b>x</NOPARSE>y"), std::string("<noparse><b>xy</noparse>"));
}

static void TestWebP(char const* fixtureDir) {
    std::string path = std::string(fixtureDir) + "/pattern.webp";
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(!bytes.empty());
    CHECK(IsWebP(bytes));
    CHECK(!IsPngOrJpeg(bytes));
    auto img = DecodeWebP(bytes);
    CHECK(img.has_value());
    if (!img)
        return;
    CHECK(img->width == 3 && img->height == 2);
    CHECK(img->rgba.size() == 3 * 2 * 4);
    // first row in memory is the bottom row of the picture: white, black, transparent
    auto px = [&](int x, int y) { return &img->rgba[(y * 3 + x) * 4]; };
    CHECK(px(0, 0)[0] == 255 && px(0, 0)[1] == 255 && px(0, 0)[2] == 255);
    CHECK(px(1, 0)[0] == 0 && px(1, 0)[3] == 255);
    CHECK(px(2, 0)[3] == 0);
    // top row: red, green, blue
    CHECK(px(0, 1)[0] == 255 && px(0, 1)[1] == 0);
    CHECK(px(1, 1)[1] == 255 && px(1, 1)[0] == 0);
    CHECK(px(2, 1)[2] == 255 && px(2, 1)[0] == 0);

    CHECK(!DecodeWebP(bytes, 2).has_value());  // larger than maxDimension
    std::vector<uint8_t> garbage = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P', 1, 2, 3};
    CHECK(!DecodeWebP(garbage).has_value());
    CHECK(!DecodeWebP(std::vector<uint8_t>{}).has_value());
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A};
    CHECK(IsPngOrJpeg(png));
    std::vector<uint8_t> gif = {'G', 'I', 'F', '8', '9', 'a'};
    CHECK(IsGif(gif));
}

static void TestTextCleanup() {
    CHECK_EQ(DecodeHtmlEntities("Rumi&#039;s Blade"), std::string("Rumi's Blade"));
    CHECK_EQ(DecodeHtmlEntities("A &amp; B &lt;3 &gt; &quot;x&quot; &apos;"), std::string("A & B <3 > \"x\" '"));
    CHECK_EQ(DecodeHtmlEntities("&#x41;&#66;&#xe9;"), std::string("AB\xC3\xA9"));
    CHECK_EQ(DecodeHtmlEntities("Tom&amp;#039;s"), std::string("Tom's"));  // double encoded (PHP)
    CHECK_EQ(DecodeHtmlEntities("a &unknown; & b &#0; &#xZZ;"), std::string("a &unknown; & b &#0; &#xZZ;"));
    CHECK_EQ(DecodeHtmlEntities("no entities"), std::string("no entities"));
    CHECK_EQ(DecodeHtmlEntities("&nbsp;x"), std::string(" x"));
    CHECK_EQ(DecodeHtmlEntities("&#128512;"), std::string("\xF0\x9F\x98\x80"));
    CHECK_EQ(PlainLine("  two\nlines\tand\x01" "ctrl  "), std::string("two lines and ctrl"));
    CHECK_EQ(PlainLine("   "), std::string(""));

    CHECK(ModMatches("custommodels", "", {"custommodels"}));
    CHECK(ModMatches("CustomModels", "", {"custommodels"}));
    CHECK(ModMatches("custom-models", "", {"custommodels"}));
    CHECK(ModMatches("", "/data/user/0/com.beatgames.beatsaber/files/mods/libcustommodels.so", {"custommodels"}));
    CHECK(ModMatches("Playlist_Core", "", {"songcore", "playlistcore"}));
    CHECK(!ModMatches("custommodelsextra", "/x/libcustommodelsextra.so", {"custommodels"}));
    CHECK(!ModMatches("", "", {"custommodels"}));

    auto parsed = ParseModelList(R"([{"saber_id":"7","saber_name":"Rumi&#039;s\nBlade","creator_name":"A &amp; B","tags":"red &amp; blue, x"}])");
    CHECK(parsed && parsed->size() == 1);
    if (parsed && parsed->size() == 1) {
        CHECK_EQ((*parsed)[0].name, std::string("Rumi's Blade"));
        CHECK_EQ((*parsed)[0].creatorName, std::string("A & B"));
        CHECK_EQ(JoinTags((*parsed)[0].tags), std::string("red & blue, x"));
    }
}

int main(int argc, char** argv) {
    TestTextCleanup();
    TestParsing();
    TestCreator();
    TestUrls();
    TestFileNames();
    TestFilterSort();
    TestWebP(argc > 1 ? argv[1] : "tests/fixtures");
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
