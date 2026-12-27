#include <curl/curl.h>
extern "C" {
#include <libavutil/log.h>
}
#include "Player.h"
#include <Alert.h>
#include <CardLayout.h>
#include <LayoutBuilder.h>
#include <Path.h>
#include <Roster.h>
#include <Screen.h>
#include <cstdlib>
#include <cstring>

namespace {
class SignIn : public BWindow {
    BMessenger target;
    BTextControl *client, *redirect;
    BStringView* status;
    BButton *open, *finish;

public:
    SignIn(BMessenger target, bool mobile)
        : BWindow(BRect(0, 0, 440, 245), "Sign in to Seaglass", B_TITLED_WINDOW,
              B_ASYNCHRONOUS_CONTROLS | B_CLOSE_ON_ESCAPE | B_NOT_ZOOMABLE)
        , target(target)
    {
        client = new BTextControl("client", "PKCE client ID",
            getenv("TIDAL_CLIENT_ID") ? getenv("TIDAL_CLIENT_ID") : "", new BMessage(Begin));
        redirect = new BTextControl("redirect", "Redirect URL", "", new BMessage(Finish));
        redirect->TextView()->HideTyping(true);
        status = new BStringView("instructions", "Use a compatible client ID to open the browser.");
        status->SetExplicitMinSize(BSize(50, B_SIZE_UNSET));
        status->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        open = new BButton("browser", "Open browser", new BMessage(Begin));
        finish = new BButton("finish", "Sign in", new BMessage(Finish));
        auto cancel = new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED));
        if (mobile) {
            BMobileKit::TouchTarget(client);
            BMobileKit::TouchTarget(redirect);
            BMobileKit::TouchTarget(open);
            BMobileKit::TouchTarget(finish);
            BMobileKit::TouchTarget(cancel);
        }
        BLayoutBuilder::Group<>(this, B_VERTICAL)
            .SetInsets(B_USE_WINDOW_INSETS)
            .Add(client)
            .Add(open)
            .Add(redirect)
            .Add(status)
            .AddGlue()
            .AddGroup(B_HORIZONTAL)
            .AddGlue()
            .Add(cancel)
            .Add(finish)
            .End();
        redirect->SetEnabled(false);
        finish->SetEnabled(false);
        SetDefaultButton(open);
        client->MakeFocus();
        ResizeTo(std::min(440.f, BScreen(this).Frame().Width() - 26), mobile ? 310 : 220);
        CenterOnScreen();
    }

    void MessageReceived(BMessage* m) override
    {
        if (m->what == Begin || m->what == Finish) {
            BMessage send(m->what);
            send.AddString("arg", m->what == Begin ? client->Text() : redirect->Text());
            target.SendMessage(&send);
            status->SetText("Connecting…");
            return;
        }
        if (m->what == Response) {
            auto error = m->GetString("error", nullptr);
            if (error) {
                status->SetText(error);
                status->SetToolTip(error);
                return;
            }
            auto url = m->GetString("url", nullptr);
            if (!url) {
                PostMessage(B_QUIT_REQUESTED);
                return;
            }
            status_t result = be_roster->Launch("application/x-vnd.Be.URL.https", 1, &url);
            if (result != B_OK && result != B_ALREADY_RUNNING) {
                status->SetText("Could not open your browser.");
                return;
            }
            status->SetText("After signing in, paste the final address above.");
            redirect->SetEnabled(true);
            finish->SetEnabled(true);
            redirect->MakeFocus();
            SetDefaultButton(finish);
            return;
        }
        BWindow::MessageReceived(m);
    }
};
}

Player::Player()
    : BWindow(BRect(0, 0, 655, 475), "Seaglass", B_TITLED_WINDOW,
          B_ASYNCHRONOUS_CONTROLS | B_QUIT_ON_WINDOW_CLOSE | B_AUTO_UPDATE_SIZE_LIMITS)
    , engine(BMessenger(this))
    , service(new Service(BMessenger(this)))
{
    auto desktop = Desktop();
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0).Add(desktop);
    presentation.reset(new BMobileKit::TouchPresentation(this, desktop, Mobile()));
    service->Run();
    timer.reset(new BMessageRunner(BMessenger(this), BMessage(Tick), 250000));
    local.title = "Local files";
    AddShortcut(B_ESCAPE, 0, new BMessage(Back));
    Update();
    ResizeTo(565, 410);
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

void Player::Login()
{
    if (login.IsValid()) {
        BLooper* looper = nullptr;
        login.Target(&looper);
        if (auto window = dynamic_cast<BWindow*>(looper))
            window->Activate();
        return;
    }
    auto window = new SignIn(BMessenger(this), presentation->IsMobile());
    login = BMessenger(window);
    window->Show();
}

void Player::Send(const char* op, const std::string& arg)
{
    BMessage msg(Request);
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
    if (m.GetInt32("serial", -1) != request)
        return;
    if (op == "begin" || op == "finish")
        login.SendMessage(&m);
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
        if (signedIn) {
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
