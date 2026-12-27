#include <curl/curl.h>
extern "C" {
#include <libavutil/log.h>
}
#include "Player.h"
#include <Alert.h>
#include <CardLayout.h>
#include <LayoutBuilder.h>
#include <Path.h>
#include <cstdlib>
#include <cstring>

Player::Player()
    : BWindow(BRect(0, 0, 655, 475), "Seaglass", B_TITLED_WINDOW,
          B_ASYNCHRONOUS_CONTROLS | B_QUIT_ON_WINDOW_CLOSE | B_AUTO_UPDATE_SIZE_LIMITS)
    , engine(BMessenger(this))
    , service(new Service(BMessenger(this)))
{
    auto desktop = Desktop();
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0).Add(desktop);
    presentation.reset(new BMobileKit::TouchPresentation(this, desktop, Mobile()));
    for (auto fields : { &desktopClient, &mobileClient }) {
        if (auto id = getenv("TIDAL_CLIENT_ID"))
            fields->id->SetText(id);
        if (auto secret = getenv("TIDAL_CLIENT_SECRET"))
            fields->secret->SetText(secret);
    }
    service->Run();
    timer.reset(new BMessageRunner(BMessenger(this), BMessage(Tick), 250000));
    local.title = "Local files";
    AddShortcut(B_ESCAPE, 0, new BMessage(Back));
    Update();
    ResizeTo(565, 455);
    CenterOnScreen();
    FindView("connect")->MakeFocus();
    BMobileKit::PrepareWindow(this, [this](bool mobile) {
        (*presentation)(mobile);
        LayoutMode();
    });
    BMobileKit::WatchIdiom(this);
}

Player::~Player()
{
    timer.reset();
    engine.Stop();
    if (service->Lock())
        service->Quit();
    sg_drop_queue(queue);
    while (auto item = list->RemoveItem(int32(0)))
        delete item;
    delete (presentation->IsMobile() ? presentation->DesktopRoot() : presentation->TouchRoot());
}

void Player::Send(const char* op, const std::string& arg, const BMessage* settings)
{
    BMessage msg(Request);
    if (settings) {
        if (settings->what == Begin) {
            msg.AddString("callback", settings->GetString("callback", ""));
            msg.AddBool("profile", settings->GetBool("profile", false));
        } else
            msg.AddString("secret", settings->GetString("secret", ""));
    }
    msg.AddString("op", op);
    msg.AddString("arg", arg.c_str());
    bool stream = !strcmp(op, "stream");
    msg.AddInt32("serial", stream ? serial : ++request);
    if (!stream)
        Status("Loading…");
    service->PostMessage(&msg);
}

void Player::Received(BMessage& m)
{
    std::string op = m.GetString("op", "");
    auto error = m.GetString("error", nullptr);
    if (op == "stream") {
        if (m.GetInt32("serial", -1) != serial)
            return;
        if (error) {
            Stop();
            Status(error);
            return;
        }
        source = m;
        engine.Play(source, serial, 0);
        return;
    }
    if (op == "begin" || op == "finish") {
        if (m.GetInt32("serial", -1) == loginRequest)
            login.SendMessage(&m);
    } else if (m.GetInt32("serial", -1) != request)
        return;
    if (error) {
        Status(error);
        return;
    }
    if (op == "begin") {
        Status("Complete sign-in in your browser.");
        return;
    }
    if (op == "logout" || op == "finish") {
        signedIn = m.GetBool("signed", false);
        if (signedIn && m.GetBool("profile", false)) {
            page = { "Profile only", { } };
            history.clear();
            Render();
            Status("Signed in to TIDAL · Profile only. Sign out to change access.");
        } else if (signedIn) {
            heading = "Liked tracks";
            Send("liked");
        } else {
            page = local;
            history.clear();
            Render();
            Status("Signed out.");
        }
        return;
    }
    BMessage results;
    if (m.FindMessage("rows", &results) != B_OK)
        return;
    if (!page.rows.empty()) {
        page.selection = list->CurrentSelection();
        history.push_back(page);
        if (history.size() > 30)
            history.erase(history.begin());
    }
    page = { heading, { } };
    for (int i = 0; i < results.CountNames(B_ANY_TYPE); ++i) {
        BMessage v;
        if (results.FindMessage(std::to_string(i).c_str(), &v) != B_OK)
            continue;
        Row row { v.GetString("kind", ""), v.GetString("key", ""), v.GetString("title", ""),
            v.GetString("artist", ""), v.GetString("album", ""),
            bigtime_t(v.GetDouble("duration", 0) * 1000000) };
        if (row.kind == "track") {
            row.id = strtoull(row.key.c_str(), nullptr, 10);
            if (!row.id)
                continue;
            tracks[row.id] = row;
        }
        page.rows.push_back(row);
    }
    Render();
    if (m.GetBool("developer", false))
        Status("Developer account · Browse your collection or open local audio to play.");
}

void Player::Files(BMessage* msg)
{
    int first = local.rows.size();
    entry_ref ref;
    for (int i = 0; msg->FindRef("refs", i, &ref) == B_OK; ++i) {
        BEntry entry(&ref, true);
        BPath path;
        if (!entry.IsFile() || entry.GetPath(&path) != B_OK)
            continue;
        Row row { "file", path.Path(), path.Leaf(), "Local file", "", 0, localId++ };
        tracks[row.id] = row;
        local.rows.push_back(row);
    }
    if (first == int(local.rows.size())) {
        Status("Choose an audio file.");
        return;
    }
    ++request;
    page = local;
    page.selection = first;
    history.clear();
    Render();
    PlayRow(first);
}

void Player::PlayRow(int index)
{
    if (index < 0 || index >= int(page.rows.size()))
        return;
    const auto& row = page.rows[index];
    if (!row.id) {
        heading = row.title;
        Send(row.kind.c_str(), row.key);
        return;
    }
    std::vector<uint64_t> ids;
    size_t start = 0;
    for (auto& t : page.rows) {
        if (!t.id)
            continue;
        if (&t == &row)
            start = ids.size();
        ids.push_back(t.id);
    }
    Start(sg_queue(queue, 1, ids.data(), ids.size(), start));
}

void Player::Stop()
{
    engine.Stop();
    ++serial;
    playing = false;
    engine.paused = false;
    engine.position = 0;
    source.MakeEmpty();
}

void Player::Start(uint64_t id)
{
    Stop();
    if (!id || !tracks.count(id)) {
        Status("End of queue");
        Update();
        return;
    }
    current = tracks.at(id);
    for (int i = 0; i < int(page.rows.size()); ++i) {
        if (page.rows[i].id == id) {
            list->Select(i);
            table->Select(i);
            list->ScrollToSelection();
            table->ScrollToSelection();
            break;
        }
    }
    duration = current.duration;
    playing = true;
    Status("Opening audio…");
    if (current.kind == "file") {
        source.AddString("path", current.key.c_str());
        engine.Play(source, serial, 0);
    } else
        Send("stream", current.key);
    Update();
}

class App : public BApplication {
    Player* window = nullptr;

public:
    App()
        : BApplication("application/x-vnd.airOS-Seaglass")
    {
    }
    void ReadyToRun() override
    {
        if (!window) {
            window = new Player;
            window->Show();
        }
    }
    void RefsReceived(BMessage* m) override
    {
        ReadyToRun();
        window->PostMessage(m);
    }
    void ArgvReceived(int32 argc, char** argv) override
    {
        BMessage refs(B_REFS_RECEIVED);
        for (int i = 1; i < argc; ++i) {
            entry_ref ref;
            if (get_ref_for_path(argv[i], &ref) == B_OK)
                refs.AddRef("refs", &ref);
        }
        if (refs.HasRef("refs"))
            RefsReceived(&refs);
    }
};
int main()
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return 1;
    av_log_set_level(AV_LOG_QUIET);
    App().Run();
    curl_global_cleanup();
    return 0;
}
