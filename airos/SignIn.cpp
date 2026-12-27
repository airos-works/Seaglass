#include "Player.h"
#include <CheckBox.h>
#include <Clipboard.h>
#include <GridView.h>
#include <LayoutBuilder.h>
#include <Roster.h>
#include <Screen.h>

extern "C" {
void* sg_listen(const char* state);
char* sg_poll(void* receiver);
void sg_close(void* receiver);
}

BView* ClientFields::Create(bool mobile)
{
    // Only buttons submit. Text controls also invoke when they lose focus.
    auto field = [mobile](const char* name, const char* label) {
        auto control = new BTextControl(name, label, "", nullptr);
        control->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        if (mobile)
            BMobileKit::TouchTarget(control);
        return control;
    };
    id = field("client", "Client ID");
    secret = field("secret", "Client secret (optional)");
    secret->TextView()->HideTyping(true);
    secret->SetToolTip("Optional. Sent only to the TIDAL token endpoint.");
    callback = field("callback", "Redirect URI");
    callback->SetText("http://127.0.0.1:53683/callback");
    callback->SetToolTip("Enter the exact registered address for your app. Leave blank for the local callback.");
    // Splitting the inputs into grid items bypasses Mobile Kit touch sizing.
    if (mobile) {
        auto stack = new BGroupView(B_VERTICAL, B_USE_HALF_ITEM_SPACING);
        BLayoutBuilder::Group<>(stack).Add(id).Add(secret).Add(callback);
        return stack;
    }
    auto group = new BGridView(B_USE_HALF_ITEM_SPACING, B_USE_HALF_ITEM_SPACING);
    BLayoutBuilder::Grid<>(group)
        .AddTextControl(id, 0, 0, B_ALIGN_RIGHT)
        .AddTextControl(secret, 0, 1, B_ALIGN_RIGHT)
        .AddTextControl(callback, 0, 2, B_ALIGN_RIGHT);
    return group;
}

void ClientFields::CopyFrom(const ClientFields& from)
{
    id->SetText(from.id->Text());
    secret->SetText(from.secret->Text());
    callback->SetText(from.callback->Text());
}

void ClientFields::Clear()
{
    id->SetText("");
    secret->SetText("");
    callback->SetText("");
}

namespace {
class SignIn : public BWindow {
    enum { EditClient = 'sCli',
        EditRedirect = 'sUrl',
        PollCallback = 'sPol',
        CopyLink = 'sCpy' };
    BMessenger target;
    ClientFields fields;
    BTextControl* redirect;
    BCheckBox* profile;
    BStringView* status;
    BButton *open, *copy, *finish;
    BString link;
    bool busy = false;
    std::unique_ptr<void, decltype(&sg_close)> receiver { nullptr, sg_close };
    std::unique_ptr<BMessageRunner> poll;
    bigtime_t deadline = 0;
    BString localState;

    void StopListening()
    {
        poll.reset();
        receiver.reset();
    }

    void CheckCallback()
    {
        if (!receiver || busy)
            return;
        if (system_time() >= deadline) {
            StopListening();
            ShowStatus("Listener timed out. Reopen the browser or paste the URL.");
            return;
        }
        if (char* url = sg_poll(receiver.get())) {
            StopListening();
            redirect->SetText(url);
            sg_free(url);
            UpdateControls();
            Activate();
            PostMessage(Finish);
        }
    }

    void UpdateControls()
    {
        bool ready = !link.IsEmpty();
        profile->SetEnabled(!busy);
        fields.id->SetEnabled(!busy);
        fields.secret->SetEnabled(!busy);
        fields.callback->SetEnabled(!busy);
        open->SetEnabled(!busy && !BString(fields.id->Text()).Trim().IsEmpty());
        copy->SetEnabled(!busy && ready);
        redirect->SetEnabled(!busy && ready);
        finish->SetEnabled(!busy && ready && !BString(redirect->Text()).Trim().IsEmpty());
        SetDefaultButton(ready ? finish : open);
    }

    void ShowStatus(const char* text)
    {
        status->SetText(text);
        status->SetToolTip(text);
    }

    void Launch()
    {
        redirect->MakeFocus();
        if (!localState.IsEmpty() && !receiver) {
            receiver.reset(sg_listen(localState.String()));
            if (receiver) {
                deadline = system_time() + 300000000;
                poll.reset(new BMessageRunner(BMessenger(this), BMessage(PollCallback), 100000));
                if (poll->InitCheck() != B_OK)
                    StopListening();
            }
        }
        ShowStatus(receiver ? "Waiting for TIDAL. Return here after signing in." : "Paste the final URL containing code= below.");
        const char* url = link.String();
        status_t result = be_roster->Launch("application/x-vnd.Be.URL.https", 1, &url);
        if (result != B_OK && result != B_ALREADY_RUNNING)
            ShowStatus("Browser unavailable. Use Copy link.");
    }

    void Copy()
    {
        bool copied = false;
        if (be_clipboard->Lock()) {
            be_clipboard->Clear();
            auto data = be_clipboard->Data();
            copied = data && data->AddData("text/plain", B_MIME_TYPE, link.String(), link.Length()) == B_OK
                && be_clipboard->Commit() == B_OK;
            be_clipboard->Unlock();
        }
        ShowStatus(copied ? "Link copied. Open it in your browser." : "Could not copy the sign-in link.");
    }

public:
    SignIn(BMessenger target, bool mobile, const ClientFields& initial)
        : BWindow(BRect(0, 0, 440, 245), "Sign in to Seaglass", B_TITLED_WINDOW,
              B_ASYNCHRONOUS_CONTROLS | B_CLOSE_ON_ESCAPE | B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS)
        , target(target)
    {
        auto form = fields.Create(mobile);
        fields.CopyFrom(initial);
        fields.id->SetModificationMessage(new BMessage(EditClient));
        fields.callback->SetModificationMessage(new BMessage(EditClient));
        profile = new BCheckBox("profile", "Profile only (no collection access)", new BMessage(EditClient));
        if (mobile)
            BMobileKit::TouchTarget(profile);
        redirect = new BTextControl("redirect", "Final URL", "", nullptr);
        redirect->SetModificationMessage(new BMessage(EditRedirect));
        redirect->TextView()->HideTyping(true);
        status = new BStringView("instructions", "Sign in to TIDAL in your browser.");
        float width = std::min(440.f, BScreen(this).Frame().Width() - 26);
        status->SetExplicitMinSize(BSize(width - 40, B_SIZE_UNSET));
        status->SetTruncation(B_TRUNCATE_END);
        status->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        open = new BButton("browser", "Open browser", new BMessage(Begin));
        copy = new BButton("copy", "Copy link", new BMessage(CopyLink));
        finish = new BButton("finish", "Sign in", new BMessage(Finish));
        auto cancel = new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED));
        if (mobile) {
            BMobileKit::TouchTarget(redirect);
            BMobileKit::TouchTarget(open);
            BMobileKit::TouchTarget(copy);
            BMobileKit::TouchTarget(finish);
            BMobileKit::TouchTarget(cancel);
        }
        auto required = new BStringView("required", "Use your app’s registered redirect URI.");
        required->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        BLayoutBuilder::Group<>(this, B_VERTICAL)
            .SetInsets(B_USE_WINDOW_INSETS)
            .Add(required)
            .Add(form)
            .Add(profile)
            .AddGroup(B_HORIZONTAL)
            .Add(open)
            .Add(copy)
            .AddGlue()
            .End()
            .Add(status)
            .Add(redirect)
            .AddGlue()
            .AddGroup(B_HORIZONTAL)
            .AddGlue()
            .Add(cancel)
            .Add(finish)
            .End();
        UpdateControls();
        if (fields.id->TextView()->TextLength() == 0)
            fields.id->MakeFocus();
        else
            open->MakeFocus();
        ResizeTo(width, mobile ? 462 : 352);
        CenterOnScreen();
    }

    void MessageReceived(BMessage* m) override
    {
        if (m->what == PollCallback) {
            CheckCallback();
            return;
        }
        if (m->what == EditClient || m->what == EditRedirect) {
            if (m->what == EditClient) {
                StopListening();
                localState.Truncate(0);
                link.Truncate(0);
                redirect->SetText("");
                ShowStatus("Sign in to TIDAL in your browser.");
            }
            UpdateControls();
            return;
        }
        if (m->what == CopyLink) {
            if (copy->IsEnabled())
                Copy();
            return;
        }
        if (m->what == Begin || m->what == Finish) {
            bool start = m->what == Begin;
            if (!(start ? open : finish)->IsEnabled())
                return;
            // Reopening the same attempt must keep the original PKCE verifier.
            if (start && !link.IsEmpty()) {
                Launch();
                return;
            }
            BMessage send(m->what);
            send.AddString("arg", BString((start ? fields.id : redirect)->Text()).Trim().String());
            if (start) {
                send.AddString("callback", fields.callback->Text());
                send.AddBool("profile", profile->Value() == B_CONTROL_ON);
            } else
                send.AddString("secret", fields.secret->Text());
            busy = target.SendMessage(&send) == B_OK;
            UpdateControls();
            ShowStatus(busy ? (start ? "Opening browser…" : "Signing in…") : "Could not contact Seaglass.");
            return;
        }
        if (m->what == Response) {
            busy = false;
            if (auto error = m->GetString("error", nullptr)) {
                UpdateControls();
                ShowStatus(error);
                return;
            }
            if (auto url = m->GetString("url", nullptr)) {
                localState = m->GetString("local_state", "");
                link = url;
                UpdateControls();
                Launch();
            } else
                PostMessage(B_QUIT_REQUESTED);
            return;
        }
        BWindow::MessageReceived(m);
    }
};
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
    auto window = new SignIn(BMessenger(this), presentation->IsMobile(), presentation->IsMobile() ? mobileClient : desktopClient);
    loginRequest = -1;
    login = BMessenger(window);
    window->Show();
}
