// Network integration test for the service layer against the live QuestSaber API.
// Only touches endpoints without a download counter (lists, thumbnails, creators,
// alternative downloads, and a 404 for a non-existent id).
// Run: sh tests/run.sh --online

#include "Remote/RemoteService.hpp"
#include "Remote/Safety.hpp"
#include "Remote/TaskRunner.hpp"
#include "Services/Services.hpp"

#include <atomic>
#include <chrono>
#include <ctime>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>

using namespace ModelDownloader;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            failures++;                                                   \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        } else                                                            \
            std::printf("ok   %s\n", #cond);                              \
    } while (0)

int main() {
    fs::path tmp = fs::temp_directory_path() / "modeldownloader-it";
    fs::remove_all(tmp);
    QuestSaber::Remote::Paths::SetGameRootForTests((tmp / "game").string());
    Services::SetCustomModelsRoot((tmp / "CustomModels").string());
    Services::SetCacheDir((tmp / "cache").string());

    auto sabers = Services::FetchList(ModelType::Saber);
    CHECK(sabers.ok && !sabers.fromCache && !sabers.notModified);
    CHECK(sabers.models.size() > 10);
    std::printf("     %zu sabers\n", sabers.models.size());
    auto again = Services::FetchList(ModelType::Saber);
    CHECK(again.ok && again.notModified);  // ETag -> 304 -> cache
    CHECK(again.models.size() == sabers.models.size());

    auto notes = Services::FetchList(ModelType::Note);
    CHECK(notes.ok);
    auto walls = Services::FetchList(ModelType::Wall);
    CHECK(walls.ok);  // currently empty
    std::printf("     %zu notes, %zu walls\n", notes.models.size(), walls.models.size());

    // alternative version: no download counter
    Model const* withAlt = nullptr;
    for (auto const& m : sabers.models)
        if (m.hasAlt) { withAlt = &m; break; }
    CHECK(withAlt != nullptr);
    if (withAlt) {
        float lastProgress = -1;
        auto result = Services::Install(*withAlt, ModelType::Saber, true, [&](float p) { lastProgress = p; });
        std::printf("     %s -> %s\n", result.fileName.c_str(), result.message.c_str());
        CHECK(result.ok);
        CHECK(lastProgress > 99.0f);
        auto path = fs::path(Services::ModelFolder(ModelType::Saber)) / result.fileName;
        CHECK(fs::exists(path) && fs::file_size(path) > 1000);
        CHECK(!fs::exists(path.string() + ".part"));
        CHECK(Services::ScanInstalled(ModelType::Saber).contains(result.fileName));
    }

    // a model that does not exist: counted endpoint answers 404 without counting
    Model gone = sabers.models.front();
    gone.id = "999999";
    auto missing = Services::Install(gone, ModelType::Saber, false, nullptr);
    std::printf("     404 -> %s\n", missing.message.c_str());
    CHECK(!missing.ok && missing.message == "This model is no longer available.");
    CHECK(!fs::exists(fs::path(Services::ModelFolder(ModelType::Saber)) / (MainFileName(gone, ModelType::Saber) + ".part")));

    // creators
    std::promise<void> resolved;
    auto creatorId = sabers.models.front().creatorId;
    Services::ResolveCreators({creatorId}, [&] { resolved.set_value(); });
    auto status = resolved.get_future().wait_for(std::chrono::seconds(20));
    CHECK(status == std::future_status::ready);
    auto creator = Services::CachedCreator(creatorId);
    CHECK(creator.has_value() && !creator->name.empty());
    if (creator) std::printf("     creator %s = %s\n", creatorId.c_str(), creator->name.c_str());

    // thumbnails (WebP) decode
    std::promise<std::shared_ptr<Services::ImageData const>> image;
    Services::LoadImage(ThumbnailUrl(sabers.models.front(), 200), [&](auto data) { image.set_value(data); });
    auto data = image.get_future().get();
    CHECK(data && data->decoded && data->decoded->width == 200);

    // remote task runner against the live API (models; BeatSaver is not reachable from CI)
    {
        namespace R = QuestSaber::Remote;
        auto previousRoot = Services::CustomModelsRoot();
        R::Paths::SetGameRootForTests((tmp / "game").string());
        Services::SetCustomModelsRoot((tmp / "game" / "Mods" / "CustomModels").string());
        R::TaskRunner runner({"1.40.8_7379", "modeldownloader", [] { return false; }, [] { return true; }, [] { return true; }});
        R::RemoteState state;
        state.deviceUid = R::NewDeviceUid();
        auto run = [&](char const* text, char const* payload = "") {
            auto parsed = R::ParseCommand(text, payload);
            if (auto* error = std::get_if<std::string>(&parsed))
                return R::TaskResult{false, false, *error};
            auto r = runner.Run(std::get<R::Command>(parsed), state, "task-test", nullptr, R::Http::SteadyNow() + 600);
            std::printf("     %s -> %s %s\n", text, r.ok ? "ok" : "FAILED:", r.ok ? r.detail.c_str() : r.error.c_str());
            return r;
        };
        // download_model.php counts downloads on QuestSaber: only with QS_COUNTED_DOWNLOADS=1
        if (std::getenv("QS_COUNTED_DOWNLOADS")) {
            auto first = run("install saber 100476");
            CHECK(first.ok && state.modelIndex.count("saber:100476"));
            auto path = state.modelIndex["saber:100476"];
            CHECK(fs::exists(path));
            auto again = run("install saber 100476");
            CHECK(again.ok && state.modelIndex["saber:100476"] == path);  // same content: no duplicate
            CHECK(std::distance(fs::directory_iterator(fs::path(path).parent_path()), fs::directory_iterator()) == 1);
            CHECK(!fs::exists(R::Paths::TmpDir() + "task-test.part"));
            auto missing = run("install saber 999999999");
            CHECK(!missing.ok && !missing.error.empty() && missing.error.size() <= 300);
            CHECK(run("delete model 100476").ok && !fs::exists(path));
            CHECK(!run("delete model 100476").ok);
        } else {
            std::printf("     (skipping counted model downloads; set QS_COUNTED_DOWNLOADS=1 to run them)\n");
        }
        auto song = run("install song 1a2b");
        CHECK(!song.ok && song.error.find("SongCore") != std::string::npos);
        CHECK(!run("delete file /sdcard/Android/data/x").ok);
        CHECK(!run("install qmod https://example.com/x.qmod").ok);
        CHECK(!run("reboot now").ok);
        Services::SetCustomModelsRoot(previousRoot);
    }

    // remote service: pairing code request/close, and an unknown device falls back to "not linked"
    {
        namespace R = QuestSaber::Remote;
        auto root = tmp / "svc";
        R::Paths::SetGameRootForTests(root.string());
        // a state that claims to be linked, with a device id the server has never seen
        R::RemoteState fake;
        fake.deviceUid = R::NewDeviceUid();
        fake.linked = true;
        fake.outbox.push_back({123456789, true, ""});
        CHECK(R::SaveState(R::Paths::StateFile(), fake));
        std::atomic<int> notices{0};
        R::Callbacks callbacks;
        callbacks.notify = [&](std::string const& text) { std::printf("     notice: %s\n", text.c_str()); notices++; };
        auto& service = R::RemoteService::Get();
        service.Start("1.40.8_7379", "modeldownloader", "test", {}, callbacks);
        service.SetGameState(R::GameState::Menu);
        auto waitFor = [&](auto pred) {
            for (int i = 0; i < 150 && !pred(); i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            return pred();
        };
        CHECK(waitFor([&] { return service.GetSnapshot().connection == R::Connection::NotLinked; }));
        CHECK(waitFor([&] { return notices.load() == 1; }));
        auto afterUnknown = R::LoadState(R::Paths::StateFile());
        CHECK(afterUnknown.unknownDevice && !afterUnknown.linked && afterUnknown.deviceUid == fake.deviceUid);
        service.RequestPairingCode();
        CHECK(waitFor([&] { return service.GetSnapshot().pairingActive; }));
        auto snap = service.GetSnapshot();
        std::printf("     pairing code ****%s, expires in %llds\n", snap.pairingCode.substr(4).c_str(),
                    static_cast<long long>(snap.pairingExpiresAt - std::time(nullptr)));
        CHECK(snap.pairingCode.size() == 6 && snap.pairingExpiresAt > std::time(nullptr));
        service.CancelPairing();
        CHECK(waitFor([&] { return !service.GetSnapshot().pairingActive; }));
        service.Reset();
        CHECK(waitFor([&] { return R::LoadState(R::Paths::StateFile()).deviceUid != fake.deviceUid; }));
        service.Stop();
        std::error_code ec;
        CHECK(fs::is_empty(R::Paths::TmpDir(), ec) || !fs::exists(R::Paths::TmpDir()));
    }

    // offline: the saved list is used, and a list without a saved copy reports no internet
    setenv("https_proxy", "http://127.0.0.1:9", 1);
    setenv("HTTPS_PROXY", "http://127.0.0.1:9", 1);
    auto offline = Services::FetchList(ModelType::Saber);
    std::printf("     offline -> %s\n", offline.error.c_str());
    CHECK(offline.ok && offline.fromCache && offline.models.size() == sabers.models.size());
    fs::remove_all(tmp / "cache");
    auto offlineNoCache = Services::FetchList(ModelType::Note);
    std::printf("     offline, no cache -> %s\n", offlineNoCache.error.c_str());
    CHECK(!offlineNoCache.ok && offlineNoCache.error.starts_with("No internet"));
    if (withAlt) {
        auto offlineInstall = Services::Install(*withAlt, ModelType::Saber, true, nullptr);
        CHECK(!offlineInstall.ok && offlineInstall.message.starts_with("No internet"));
        // the earlier installed file is untouched by the failed reinstall
        CHECK(fs::exists(fs::path(Services::ModelFolder(ModelType::Saber)) / offlineInstall.fileName));
    }

    fs::remove_all(tmp);
    std::printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
