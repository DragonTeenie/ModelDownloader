#include "Remote/RemoteService.hpp"

#include "Core/Model.hpp"
#include "CustomLogger.hpp"
#include "Remote/Http.hpp"
#include "Remote/Protocol.hpp"
#include "Remote/QMod.hpp"
#include "Remote/Safety.hpp"
#include "Remote/State.hpp"
#include "Remote/TaskRunner.hpp"
#include "Services/Services.hpp"

#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <ctime>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <thread>

namespace QuestSaber::Remote {

    char const* ConnectionName(Connection c) {
        switch (c) {
            case Connection::Disabled: return "Off";
            case Connection::NotLinked: return "Not linked";
            case Connection::Connecting: return "Connecting";
            case Connection::Online: return "Online";
            case Connection::Offline: return "Offline";
            case Connection::Error: return "Error";
        }
        return "";
    }

    namespace {
        constexpr int64_t FastSeconds = 3;
        constexpr int64_t FastWindow = 120;
        constexpr int64_t MenuSeconds = 20;
        constexpr int64_t LevelSeconds = 60;
        constexpr int64_t MaxBackoff = 120;  // well below the server's 180 s online window
        constexpr int64_t PairingPollSeconds = 2;
        constexpr int64_t TaskTimeout = 600;
        constexpr int64_t ModSyncInterval = 600;
        constexpr int64_t Never = INT64_MAX / 4;

        int64_t WallNow() { return static_cast<int64_t>(std::time(nullptr)); }
    }

    struct RemoteService::Impl {
        // ---- set once ----
        std::string gameVersion, selfId, appVersion;
        Callbacks callbacks;

        // ---- shared, guarded by m ----
        mutable std::mutex m;
        std::condition_variable cv;
        bool wake = false;
        Settings settings;
        GameState game = GameState::Loading;
        bool focused = true;
        bool paused = false;
        bool screenOpen = false;
        bool screenJustOpened = false;
        bool pairingRequested = false;
        bool pairingCancelRequested = false;
        bool resetRequested = false;
        bool pollNowRequested = false;
        Snapshot snap;
        std::thread thread;

        std::atomic<bool> stop{false};
        std::atomic<int> gameAtomic{static_cast<int>(GameState::Loading)};

        // ---- worker only ----
        RemoteState state;
        std::unique_ptr<Http::Client> client;
        std::unique_ptr<TaskRunner> runner;
        std::mt19937 rng{std::random_device{}()};
        std::string etag;
        int64_t nextPoll = 0;
        int64_t fastUntil = 0;
        int failures = 0;
        std::string lastError;
        Connection connection = Connection::NotLinked;
        int64_t lastContact = 0;
        // pairing
        std::string code;
        int64_t codeExpiresAt = 0;
        int64_t nextPairingPoll = 0;
        bool pairingWhileLinked = false;
        bool pairingRequesting = false;
        std::string pairingError;
        // running task
        std::string currentTask;
        int64_t currentTaskId = 0;
        // notices collected for the menu
        int installed = 0, otherDone = 0, failed = 0;
        bool songsDirty = false;
        bool restartNotice = false;
        int modChanges = 0;
        bool notLinkedNotice = false;
        bool notLinkedShown = false;
        // mod sync
        bool modSyncNeeded = true;
        int64_t lastModSyncCheck = 0;
        std::set<std::string> loggedEndpoints;

        // ---- worker ----
        void Run();
        void Step();
        int64_t NextWake() const;
        void Publish();
        GameState Game() const { return static_cast<GameState>(gameAtomic.load()); }
        Settings CurrentSettings() const {
            std::lock_guard lock(m);
            return settings;
        }
        bool Focused() const {
            std::lock_guard lock(m);
            return focused && !paused;
        }
        void Save() { SaveState(Paths::StateFile(), state); }
        int64_t Jitter(int64_t base) { return base + std::uniform_int_distribution<int64_t>(0, std::max<int64_t>(1, base / 5))(rng); }
        bool SleepInterruptible(int64_t seconds);
        void LogRawOnce(char const* endpoint, std::string const& body);
        std::string Url(char const* endpoint) const { return std::string(Http::ApiBase) + endpoint; }

        void RegisterPairing();
        void PollPairing();
        void ClosePairing();
        void RefreshAccounts();
        void DoReset();
        void PollTasks();
        void Execute(Task const& task, Command const& command);
        bool Report(int64_t id, bool ok, std::string const& error);
        void FlushOutbox();
        void HandleUnknownDevice();
        void ModSync(bool force);
        void MenuNotices();
        void Schedule();
    };

    RemoteService& RemoteService::Get() {
        // leaked on purpose: no static destructors racing the worker at exit
        static RemoteService* instance = new RemoteService();
        return *instance;
    }

    void RemoteService::Start(std::string gameVersion, std::string selfId, std::string appVersion, Settings settings, Callbacks callbacks) {
        if (impl)
            return;
        impl = new Impl();
        impl->gameVersion = std::move(gameVersion);
        impl->selfId = std::move(selfId);
        impl->appVersion = std::move(appVersion);
        impl->settings = settings;
        impl->callbacks = std::move(callbacks);
        impl->thread = std::thread([i = impl] { i->Run(); });
    }

    void RemoteService::Stop() {
        if (!impl || !impl->thread.joinable())
            return;
        {
            std::lock_guard lock(impl->m);
            impl->stop = true;
        }
        impl->cv.notify_all();
        impl->thread.join();
    }

    namespace {
        template <class F>
        void Signal(RemoteService::Impl* impl, F&& change) {
            if (!impl)
                return;
            {
                std::lock_guard lock(impl->m);
                change();
                impl->wake = true;
            }
            impl->cv.notify_all();
        }
    }

    void RemoteService::SetGameState(GameState state) {
        Signal(impl, [&] {
            if (impl->game == GameState::Level && state != GameState::Level)
                impl->pollNowRequested = true;  // run what was deferred during the level
            if (state != GameState::Level)
                impl->paused = false;
            impl->game = state;
            impl->gameAtomic = static_cast<int>(state);
        });
    }
    void RemoteService::SetFocused(bool focused) {
        Signal(impl, [&] {
            if (focused && !impl->focused)
                impl->pollNowRequested = true;  // poll once on return
            impl->focused = focused;
        });
    }
    void RemoteService::SetPaused(bool paused) {
        Signal(impl, [&] {
            if (!paused && impl->paused)
                impl->pollNowRequested = true;
            impl->paused = paused;
        });
    }
    void RemoteService::SetSettings(Settings settings) {
        Signal(impl, [&] {
            if (settings.enabled && !impl->settings.enabled)
                impl->pollNowRequested = true;
            impl->settings = settings;
        });
    }
    void RemoteService::SetRemoteScreenOpen(bool open) {
        Signal(impl, [&] {
            if (open && !impl->screenOpen)
                impl->screenJustOpened = true;
            impl->screenOpen = open;
            if (!open && !impl->snap.pairingCode.empty())
                impl->pairingCancelRequested = true;  // closing the screen closes the code
        });
    }
    void RemoteService::RequestPairingCode() {
        Signal(impl, [&] {
            impl->pairingRequested = true;
            impl->snap.pairingRequesting = true;
            impl->snap.pairingError.clear();
        });
    }
    void RemoteService::CancelPairing() { Signal(impl, [&] { impl->pairingCancelRequested = true; }); }
    void RemoteService::Reset() { Signal(impl, [&] { impl->resetRequested = true; }); }
    void RemoteService::PollNow() { Signal(impl, [&] { impl->pollNowRequested = true; }); }

    Snapshot RemoteService::GetSnapshot() const {
        if (!impl)
            return {};
        std::lock_guard lock(impl->m);
        return impl->snap;
    }

    // ---- Worker -------------------------------------------------------------------------

    void RemoteService::Impl::Run() {
        // Downloads and unzipping must never compete with the game's render threads.
        setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
        try {
            client = std::make_unique<Http::Client>();
            state = LoadState(Paths::StateFile());
            TaskRunner::CleanTmp(gameVersion);
            TaskEnvironment env;
            env.gameVersion = gameVersion;
            env.selfId = selfId;
            env.songCoreLoaded = callbacks.songCoreLoaded;
            env.playlistsSupported = callbacks.playlistsSupported;
            env.allowRemoteMods = [this] { return CurrentSettings().allowRemoteMods; };
            runner = std::make_unique<TaskRunner>(std::move(env));
            connection = state.linked && !state.unknownDevice ? Connection::Connecting : Connection::NotLinked;
            LOG_INFO("Remote started (linked: {})", state.linked && !state.unknownDevice);
        } catch (std::exception const& e) {
            LOG_ERROR("Remote could not start: {}", e.what());
            return;
        }
        Publish();

        while (true) {
            {
                std::unique_lock lock(m);
                int64_t wakeAt = NextWake();
                int64_t now = Http::SteadyNow();
                if (!wake && wakeAt > now) {
                    if (wakeAt >= Never)
                        cv.wait(lock, [&] { return stop.load() || wake; });
                    else
                        cv.wait_for(lock, std::chrono::seconds(wakeAt - now), [&] { return stop.load() || wake; });
                }
                if (stop)
                    break;
                wake = false;
            }
            try {
                Step();
            } catch (std::exception const& e) {
                LOG_ERROR("Remote step failed: {}", e.what());
                failures++;
                Schedule();
            }
        }
        // best effort: don't leave a pairing code open after the game closes
        if (!code.empty())
            ClosePairing();
    }

    int64_t RemoteService::Impl::NextWake() const {
        // called with m held
        if (!settings.enabled || !focused || paused)
            return Never;
        int64_t next = Never;
        if (!code.empty())
            next = std::min(next, nextPairingPoll);
        // tasks wait for the menu at startup: nothing runs during the loading screens
        if (state.linked && !state.unknownDevice && game != GameState::Loading)
            next = std::min(next, nextPoll);
        return next;
    }

    bool RemoteService::Impl::SleepInterruptible(int64_t seconds) {
        std::unique_lock lock(m);
        cv.wait_for(lock, std::chrono::seconds(seconds), [&] { return stop.load(); });
        return !stop;
    }

    void RemoteService::Impl::LogRawOnce(char const* endpoint, std::string const& body) {
        if (!loggedEndpoints.insert(endpoint).second)
            return;
        std::string text = body.substr(0, 400);
        if (!code.empty()) {
            // never log a pairing code (only its last two characters)
            for (size_t pos; (pos = text.find(code)) != std::string::npos;)
                text.replace(pos, code.size(), MaskCode(code));
        }
        for (size_t pos; (pos = text.find(state.deviceUid)) != std::string::npos;)
            text.replace(pos, state.deviceUid.size(), "<device_uid>");
        LOG_DEBUG("Raw {} response: {}", endpoint, text);
    }

    void RemoteService::Impl::Step() {
        bool pairing, cancelPairing, reset, pollNow, justOpened;
        Settings current;
        {
            std::lock_guard lock(m);
            pairing = std::exchange(pairingRequested, false);
            cancelPairing = std::exchange(pairingCancelRequested, false);
            reset = std::exchange(resetRequested, false);
            pollNow = std::exchange(pollNowRequested, false);
            justOpened = std::exchange(screenJustOpened, false);
            current = settings;
        }
        int64_t now = Http::SteadyNow();
        if (reset)
            DoReset();
        if (!current.enabled) {
            if (!code.empty())
                ClosePairing();
            connection = Connection::Disabled;
            Publish();
            return;
        }
        if (cancelPairing)
            ClosePairing();
        if (pairing)
            RegisterPairing();
        if (justOpened) {
            fastUntil = now + FastWindow;
            nextPoll = std::min(nextPoll, now);
            RefreshAccounts();
        }
        if (pollNow)
            nextPoll = now;
        if (!Focused()) {
            Publish();
            return;
        }
        if (!code.empty() && Http::SteadyNow() >= nextPairingPoll)
            PollPairing();
        if (Game() == GameState::Menu)
            MenuNotices();
        if (state.linked && !state.unknownDevice && Game() != GameState::Loading && Http::SteadyNow() >= nextPoll)
            PollTasks();
        if (Game() == GameState::Menu)
            MenuNotices();
        Publish();
    }

    void RemoteService::Impl::Schedule() {
        int64_t now = Http::SteadyNow();
        int64_t interval;
        if (failures > 0) {
            int shift = std::min(failures - 1, 5);
            interval = std::min<int64_t>(MaxBackoff, 5LL << shift);
            interval = std::min<int64_t>(MaxBackoff, Jitter(interval));
        } else if (now < fastUntil) {
            interval = FastSeconds;
        } else if (Game() == GameState::Level) {
            interval = LevelSeconds;
        } else {
            interval = MenuSeconds;
        }
        nextPoll = now + interval;
    }

    // ---- Pairing ------------------------------------------------------------------------

    void RemoteService::Impl::RegisterPairing() {
        if (!code.empty())
            ClosePairing();
        pairingRequesting = true;
        pairingError.clear();
        Publish();
        auto response = client->PostForm(Url("pairing_register.php"), {{"device_uid", state.deviceUid}});
        pairingRequesting = false;
        auto parsed = response.Ok() ? ParsePairingRegister(response.body, WallNow()) : std::nullopt;
        if (parsed)
            code = parsed->code;
        LogRawOnce("pairing_register", response.body);
        if (!parsed) {
            auto server = ServerError(response.body);
            pairingError = !response.error.empty() ? response.error
                           : !server.empty()        ? server
                                                    : "Could not get a code from QuestSaber (HTTP " + std::to_string(response.status) + ").";
            LOG_ERROR("Pairing code request failed (HTTP {})", response.status);
            return;
        }
        codeExpiresAt = parsed->expiresAt > 0 ? parsed->expiresAt : WallNow() + 600;
        pairingWhileLinked = state.linked && !state.unknownDevice;
        nextPairingPoll = Http::SteadyNow() + PairingPollSeconds;
        LOG_INFO("Pairing code {} issued", MaskCode(code));
    }

    void RemoteService::Impl::PollPairing() {
        nextPairingPoll = Http::SteadyNow() + PairingPollSeconds;
        if (WallNow() >= codeExpiresAt) {
            ClosePairing();
            pairingError = "The code expired. Get a new code to try again.";
            return;
        }
        auto response = client->Get(Url("pairing_status.php?device_uid=") + state.deviceUid);
        LogRawOnce("pairing_status", response.body);
        if (!response.Ok())
            return;  // keep trying until the code expires
        auto status = ParsePairingStatus(response.body);
        if (!status)
            return;
        if (status->expired) {
            ClosePairing();
            pairingError = "The code expired. Get a new code to try again.";
            return;
        }
        // when already linked "connected" is always true; only a claimed code means a new account
        bool success = pairingWhileLinked ? status->claimed : (status->claimed || status->connected);
        if (!success)
            return;
        LOG_INFO("Headset linked");
        state.linked = true;
        state.unknownDevice = false;
        if (!status->accounts.empty())
            state.accounts = status->accounts;
        Save();
        ClosePairing();
        notLinkedShown = false;
        lastContact = WallNow();
        connection = Connection::Online;
        failures = 0;
        etag.clear();
        modSyncNeeded = true;
        fastUntil = Http::SteadyNow() + FastWindow;
        nextPoll = Http::SteadyNow();
        RefreshAccounts();
    }

    void RemoteService::Impl::ClosePairing() {
        if (code.empty())
            return;
        auto response = client->PostJson(Url("pairing_close.php"), "{\"code\":" + JsonString(code) + "}");
        LogRawOnce("pairing_close", response.body);
        code.clear();
        codeExpiresAt = 0;
    }

    void RemoteService::Impl::RefreshAccounts() {
        if (!state.linked || state.unknownDevice)
            return;
        auto response = client->Get(Url("pairing_status.php?device_uid=") + state.deviceUid);
        LogRawOnce("pairing_status", response.body);
        if (!response.Ok())
            return;
        auto status = ParsePairingStatus(response.body);
        if (status && !status->accounts.empty() && status->accounts != state.accounts) {
            state.accounts = status->accounts;
            Save();
        }
    }

    void RemoteService::Impl::DoReset() {
        ClosePairing();
        RemoteState fresh;
        fresh.deviceUid = NewDeviceUid();
        // keep the model index and the list of mods we installed
        fresh.modelIndex = std::move(state.modelIndex);
        fresh.mods = std::move(state.mods);
        state = std::move(fresh);
        Save();
        etag.clear();
        failures = 0;
        lastContact = 0;
        notLinkedShown = false;
        notLinkedNotice = false;
        pairingError.clear();
        connection = Connection::NotLinked;
        LOG_INFO("Remote reset: new device id");
    }

    // ---- Tasks ---------------------------------------------------------------------------

    void RemoteService::Impl::HandleUnknownDevice() {
        LOG_INFO("Server does not know this headset: not linked");
        state.unknownDevice = true;
        state.linked = false;
        Save();
        connection = Connection::NotLinked;
        etag.clear();
        if (!notLinkedShown) {
            notLinkedShown = true;
            notLinkedNotice = true;
        }
    }

    bool RemoteService::Impl::Report(int64_t id, bool ok, std::string const& error) {
        auto response = client->PostJson(Url("tasks_complete.php"), CompletionJson(state.deviceUid, id, ok, error));
        LogRawOnce("tasks_complete", response.body);
        if (response.Ok()) {
            state.RemoveFromOutbox(id);
            Save();
            return true;
        }
        if (response.status == 404) {
            HandleUnknownDevice();
            return false;
        }
        if (response.status >= 400 && response.status < 500 && response.status != 408 && response.status != 429) {
            // 403: not (or no longer) our task. Final: retrying cannot help.
            LOG_ERROR("Completion of task {} refused (HTTP {}): {}", id, response.status, ServerError(response.body));
            state.RemoveFromOutbox(id);
            Save();
            return true;
        }
        return false;  // network trouble: stays in the outbox
    }

    void RemoteService::Impl::FlushOutbox() {
        auto pending = state.outbox;
        for (auto const& c : pending) {
            if (stop || state.unknownDevice)
                return;
            if (!Report(c.id, c.ok, c.error))
                return;
        }
    }

    void RemoteService::Impl::PollTasks() {
        FlushOutbox();
        if (state.unknownDevice || stop)
            return;
        std::vector<std::string> headers;
        if (!etag.empty())
            headers.push_back("If-None-Match: " + etag);
        auto response = client->Get(Url("tasks_pending.php?device_uid=") + state.deviceUid, headers);
        LogRawOnce("tasks_pending", response.body);
        if (response.status == 404) {
            HandleUnknownDevice();
            return;
        }
        bool notModified = response.status == 304;
        if (!notModified && !response.Ok()) {
            failures++;
            connection = response.curlCode != 0 ? Connection::Offline : Connection::Error;
            lastError = !response.error.empty() ? response.error : "QuestSaber answered HTTP " + std::to_string(response.status) + ".";
            Schedule();
            return;
        }
        if (!notModified) {
            auto tasks = ParseTasks(response.body);
            if (!tasks) {
                failures++;
                connection = Connection::Error;
                lastError = "Unexpected answer from QuestSaber.";
                Schedule();
                return;
            }
            // tasks_pending hands each task out once (it marks them as processing),
            // so keep them locally until they're done
            std::vector<InboxTask> fetched;
            for (auto const& task : *tasks)
                fetched.push_back({task.id, task.command, task.payload, task.priority});
            if (state.AddToInbox(fetched))
                Save();
            etag = response.etag;
        }
        failures = 0;
        lastError.clear();
        lastContact = WallNow();
        connection = Connection::Online;

        bool ranAny = false;
        auto inbox = state.inbox;  // RecordDone removes entries while we go
        for (auto const& entry : inbox) {
            if (stop || state.unknownDevice)
                break;
            Task task{entry.id, entry.command, entry.payload, entry.priority, {}};
            if (auto done = state.FindDone(task.id)) {
                // ran before (e.g. the report got lost): report again, never run twice
                Report(done->id, done->ok, done->error);
                continue;
            }
            auto parsed = ParseCommand(task.command, task.payload);
            if (auto* refusal = std::get_if<std::string>(&parsed)) {
                state.RecordDone({task.id, false, *refusal, CleanMessage(task.command, 60), WallNow()});
                Save();
                failed++;
                Report(task.id, false, *refusal);
                ranAny = true;
                continue;
            }
            auto const& command = std::get<Command>(parsed);
            if (Game() == GameState::Level && command.kind != CommandKind::InstallModel)
                continue;  // stays in the inbox until the menu
            Execute(task, command);
            ranAny = true;
            Publish();
        }
        if (ranAny)
            fastUntil = Http::SteadyNow() + FastWindow;
        if (!state.unknownDevice) {
            if (modSyncNeeded)
                ModSync(true);
            else if (Http::SteadyNow() - lastModSyncCheck >= ModSyncInterval)
                ModSync(false);
        }
        Schedule();
    }

    void RemoteService::Impl::Execute(Task const& task, Command const& command) {
        std::string title = command.Describe();
        {
            currentTask = title;
            currentTaskId = task.id;
            Publish();
        }
        int64_t deadline = Http::SteadyNow() + TaskTimeout;
        bool small = Game() == GameState::Level;
        bool levelCancelled = false;
        auto cancelled = [&]() -> bool {
            if (stop)
                return true;
            // large work is paused while playing; small model downloads may continue
            if (!small && Game() == GameState::Level) {
                levelCancelled = true;
                return true;
            }
            return false;
        };
        static constexpr int64_t Backoff[] = {2, 6, 18};
        TaskResult result;
        for (int attempt = 0;; attempt++) {
            result = runner->Run(command, state, "task-" + std::to_string(task.id), cancelled, deadline, small);
            if (result.ok || result.deferred || levelCancelled || stop || !result.retryable || attempt >= 3 ||
                Http::SteadyNow() >= deadline)
                break;
            LOG_INFO("Task {} attempt {} failed, retrying", task.id, attempt + 1);
            if (!SleepInterruptible(Jitter(Backoff[attempt])))
                break;
        }
        currentTask.clear();
        currentTaskId = 0;
        if (result.deferred || levelCancelled || (stop && !result.ok))
            return;  // unfinished: stays in the inbox and runs later
        if (!result.ok && Http::SteadyNow() >= deadline)
            result.error = "The task took longer than 10 minutes and was stopped.";
        LOG_INFO("Task {} {}", task.id, result.ok ? "done" : "failed");
        state.RecordDone({task.id, result.ok, result.ok ? std::string() : result.error, title, WallNow()});
        Save();
        if (result.ok) {
            if (command.kind == CommandKind::InstallModel || command.kind == CommandKind::InstallSong ||
                command.kind == CommandKind::InstallPlaylist || command.kind == CommandKind::InstallQmod)
                installed++;
            else
                otherDone++;
        } else {
            failed++;
        }
        if (result.modsChanged) {
            modChanges++;
            restartNotice = true;
            modSyncNeeded = true;
        }
        if (result.songsChanged)
            songsDirty = true;
        Report(task.id, result.ok, result.error);
    }

    // ---- mod_sync ---------------------------------------------------------------------------

    void RemoteService::Impl::ModSync(bool force) {
        lastModSyncCheck = Http::SteadyNow();
        QMod::Manager manager(gameVersion, selfId);
        manager.Load();
        std::map<std::string, std::pair<std::string, int64_t>> records;
        for (auto const& [id, record] : state.mods)
            records[id] = {record.installedBy, record.installedTimestamp};
        std::string modState = QMod::ModStateJson(manager, records);

        std::string files = "{";
        for (auto type : {ModelDownloader::ModelType::Saber, ModelDownloader::ModelType::Note, ModelDownloader::ModelType::Wall}) {
            if (files.size() > 1)
                files += ",";
            files += JsonString(ModelDownloader::GetTypeInfo(type).folder) + ":[";
            bool first = true;
            for (auto const& name : ModelDownloader::Services::ScanInstalled(type)) {
                if (name.ends_with(".part") || name.ends_with(".tmp"))
                    continue;
                files += (first ? "" : ",") + JsonString(name);
                first = false;
            }
            files += "]";
        }
        files += "}";

        auto hash = std::to_string(std::hash<std::string>{}(modState + files));
        if (!force && hash == state.lastModSyncHash)
            return;
        std::string body = "{\"device_uid\":" + JsonString(state.deviceUid) + ",\"mod_state\":" + modState +
                           ",\"bs_version\":" + JsonString(gameVersion) + ",\"installed_files\":" + files +
                           ",\"app_version\":" + JsonString(appVersion) + "}";
        auto response = client->PostJson(Url("mod_sync.php"), body);
        LogRawOnce("mod_sync", response.body);
        if (response.Ok()) {
            state.lastModSyncHash = hash;
            state.lastModSyncTime = WallNow();
            modSyncNeeded = false;
            Save();
        } else if (response.status == 404) {
            HandleUnknownDevice();
        } else if (response.status >= 400 && response.status < 500) {
            LOG_ERROR("mod_sync refused (HTTP {}): {}", response.status, ServerError(response.body));
            modSyncNeeded = false;  // resending the same body won't help; the next change sends again
        }
    }

    // ---- Notices -----------------------------------------------------------------------------

    void RemoteService::Impl::MenuNotices() {
        // menu only, nothing pops up during a level
        if (songsDirty) {
            songsDirty = false;
            if (callbacks.refreshSongs)
                callbacks.refreshSongs();
        }
        bool show = CurrentSettings().showNotifications && callbacks.notify;
        if (installed + otherDone + failed > 0) {
            if (show) {
                std::string text;
                auto plural = [](int n, char const* one, char const* many) { return std::to_string(n) + " " + (n == 1 ? one : many); };
                if (installed > 0)
                    text = plural(installed, "item installed", "items installed");
                if (otherDone > 0)
                    text += (text.empty() ? "" : ", ") + plural(otherDone, "change made", "changes made");
                if (failed > 0)
                    text += (text.empty() ? "" : ", ") + std::to_string(failed) + " failed";
                callbacks.notify("QuestSaber remote: " + text);
            }
            installed = otherDone = failed = 0;
        }
        if (restartNotice) {
            restartNotice = false;
            if (show)
                callbacks.notify("Restart Beat Saber to apply " + std::to_string(modChanges) + (modChanges == 1 ? " mod change" : " mod changes"));
        }
        if (notLinkedNotice) {
            notLinkedNotice = false;
            if (show)
                callbacks.notify("QuestSaber remote: not linked. Open the Remote settings to link this headset again.");
        }
    }

    void RemoteService::Impl::Publish() {
        Snapshot s;
        {
            std::lock_guard lock(m);
            s.enabled = settings.enabled;
        }
        s.linked = state.linked && !state.unknownDevice;
        s.connection = !s.enabled ? Connection::Disabled : !s.linked ? Connection::NotLinked : connection;
        s.statusText = ConnectionName(s.connection);
        if ((s.connection == Connection::Offline || s.connection == Connection::Error) && !lastError.empty())
            s.statusText += ": " + lastError;
        s.lastContact = lastContact;
        s.accounts = state.accounts;
        s.pairingActive = !code.empty();
        s.pairingRequesting = pairingRequesting;
        s.pairingCode = code;
        s.pairingExpiresAt = codeExpiresAt;
        s.pairingError = pairingError;
        s.currentTask = currentTask;
        s.pendingModChanges = modChanges;
        s.certificatesVerified = Http::VerifyingCertificates();
        if (!currentTask.empty())
            s.activity.push_back({currentTaskId, currentTask, false, true, {}, WallNow()});
        for (auto it = state.done.rbegin(); it != state.done.rend() && s.activity.size() < 10; ++it)
            s.activity.push_back({it->id, it->title, it->ok, false, it->error, it->time});
        {
            std::lock_guard lock(m);
            s.pairingRequesting = s.pairingRequesting || pairingRequested;
            snap = std::move(s);
        }
        if (callbacks.changed)
            callbacks.changed();
    }
}
