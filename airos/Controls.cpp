#include <algorithm>
#include "Player.h"
#include <Alert.h>
#include <CardLayout.h>
#include <Path.h>
#include <cstdio>

using namespace BMobileKit;

static std::string TimeText(bigtime_t micros)
{
    int64_t s = std::max<bigtime_t>(micros, 0) / 1000000;
    char text[40];
    snprintf(text, sizeof(text), "%ld:%02ld", long(s / 60), long(s % 60));
    return text;
}

static void ShowView(BView* view, bool show)
{
    if (view->IsHidden(view) == show) {
        if (show)
            view->Show();
        else
            view->Hide();
    }
}

void Player::Status(const char* text)
{
    for (auto label : { status, touchStatus }) {
        label->SetText(text);
        label->SetToolTip(text);
    }
}

void Player::Progress()
{
    bigtime_t pos = engine.position;
    elapsed->SetText(TimeText(pos).c_str());
    remaining->SetText(TimeText(duration).c_str());
    if (!slider->Tracking())
        slider->SetValue(duration > 0 ? int32(1000. * pos / duration) : 0);
    display->SetProgress(pos, duration);
}

void Player::Update()
{
    bool hasTrack = current.id != 0;
    bool pause = playing && !engine.paused;
    bool canPlay = hasTrack
        || std::any_of(page.rows.begin(), page.rows.end(), [](const auto& r) { return r.id != 0; });
    bool canNext = Queue(7) != 0;
    ShowView(toolbar, signedIn || !page.title.empty());
    ShowView(touchBar, signedIn || !page.title.empty());
    ShowView(desktopControls, canPlay);
    ShowView(mobileControls, canPlay);
    const char* label = pause ? "Pause" : "Play";
    play->SetLabel(label);
    playItem->SetLabel(label);
    touchPlay->SetGlyph(pause ? B_GLYPH_PAUSE : B_GLYPH_PLAY);
    touchPlay->SetAccessibleName(label);
    play->SetEnabled(canPlay);
    playItem->SetEnabled(canPlay);
    touchPlay->SetEnabled(canPlay);
    next->SetEnabled(canNext);
    nextItem->SetEnabled(canNext);
    touchNext->SetEnabled(canNext);
    prev->SetEnabled(hasTrack);
    prevItem->SetEnabled(hasTrack);
    touchPrev->SetEnabled(hasTrack);
    slider->SetEnabled(playing && duration > 0 && !source.IsEmpty());
    shuffleItem->SetMarked(shuffle);
    repeatItem->SetLabel(repeat == 1 ? "Repeat all" : repeat == 2 ? "Repeat one" : "Repeat");
    repeatItem->SetMarked(repeat > 0);
    const char* action = signedIn ? "Sign out" : "Sign in…";
    account->SetLabel(action);
    accountItem->SetLabel(action);
    display->SetRepeat(repeat);
    display->SetShuffle(shuffle);
    display->SetText(current.title.c_str(), current.artist.c_str(), current.album.c_str());
    std::string title = current.title;
    if (!current.artist.empty())
        title += "  ·  " + current.artist;
    now->SetText(title.c_str());
    now->SetToolTip(title.c_str());
    back->SetEnabled(!history.empty());
    touchBack->SetEnabled(!history.empty());
    int i = list->CurrentSelection();
    addItem->SetEnabled(hasTrack && i >= 0 && i < int(page.rows.size()) && page.rows[i].id);
    Progress();
}

void Player::Render()
{
    while (auto item = list->RemoveItem(int32(0)))
        delete item;
    table->RemoveRows();
    for (auto& r : page.rows) {
        std::string detail = r.artist;
        if (!r.album.empty())
            detail += "  ·  " + r.album;
        if (r.kind == "preview")
            detail = "Track";
        else if (!r.id)
            detail = r.kind + (detail.empty() ? "" : "  ·  " + detail);
        if (r.duration)
            detail += "  ·  " + TimeText(r.duration);
        list->AddItem(new BStringItem((r.title + "    " + detail).c_str()));
        auto row = new TableRow(r.title.c_str(), detail.c_str(), new BMessage(SelectRow));
        if (!r.id && r.kind != "preview")
            row->SetAccessory(B_ROW_CHEVRON);
        table->AddItem(row);
    }
    int card = page.title.empty() && !signedIn ? 0 : (page.rows.empty() ? 2 : 1);
    desktopCards->CardLayout()->SetVisibleItem(card);
    mobileCards->CardLayout()->SetVisibleItem(card);
    table->SetEmptyText("No results");
    if (!page.rows.empty()) {
        int index = std::max(0, page.selection);
        list->Select(index);
        table->Select(index);
        list->ScrollToSelection();
        table->ScrollToSelection();
    }
    auto text = page.title + "  ·  "
        + (page.rows.empty() ? "No results" : std::to_string(page.rows.size()) + " items");
    Status(card ? text.c_str() : "");
    Update();
}

void Player::MessageReceived(BMessage* m)
{
    bool mobile = presentation && presentation->IsMobile();
    switch (m->what) {
    case B_MOBILE_VIEW_CHANGED: {
        bool active = m->GetBool("mobile", false);
        if (active != mobile) {
            auto from = mobile ? touchQuery : query;
            (mobile ? query : touchQuery)->SetText(from->Text());
            (active ? mobileClient : desktopClient).CopyFrom(mobile ? mobileClient : desktopClient);
            (*presentation)(active);
            LayoutMode();
        }
        break;
    }
    case B_MOBILE_IDIOM_CHANGED:
        LayoutMode();
        break;
    case Tick:
        if (playing)
            Progress();
        break;
    case Pick:
        Update();
        break;
    case ShowInfo:
        (new BAlert("About Seaglass",
             "Seaglass 0.6.0 for air/OS\n\nUnofficial client, not affiliated with "
             "TIDAL\n\nBeBanana1 and contributors · GPL-3.0",
             "OK"))
            ->Go(nullptr);
        break;
    case More: {
        auto sheet = new ActionSheet(this, "Seaglass");
        sheet->AddAction("Open files…", BMessage(OpenFiles));
        if (!local.rows.empty())
            sheet->AddAction("Local files", BMessage(Local));
        if (signedIn) {
            sheet->AddAction("Liked tracks", BMessage(Liked));
            sheet->AddAction("Playlists", BMessage(Playlists));
        }
        sheet->AddAction(signedIn ? "Sign out" : "Sign in…", BMessage(Account));
        sheet->AddAction("About Seaglass…", BMessage(ShowInfo));
        sheet->OpenFrom(more);
        break;
    }
    case OpenFiles:
        if (!panel) {
            BMessenger to(this);
            panel.reset(new BFilePanel(B_OPEN_PANEL, &to, nullptr, B_FILE_NODE, true));
        }
        panel->Show();
        break;
    case B_REFS_RECEIVED:
    case B_SIMPLE_DATA:
        Files(m);
        break;
    case Account:
        if (!signedIn) {
            Login();
            break;
        }
        Stop();
        Queue(8);
        current = { };
        repeat = 0;
        shuffle = false;
        duration = 0;
        tracks.clear();
        for (const auto& row : local.rows)
            tracks[row.id] = row;
        signedIn = false;
        history.clear();
        page = local;
        Render();
        desktopClient.Clear();
        mobileClient.Clear();
        Send("logout");
        break;
    case Begin:
    case Finish:
        Send(m->what == Begin ? "begin" : "finish", m->GetString("arg", ""), m);
        loginRequest = request;
        break;
    case Find:
        if (!signedIn) {
            Login();
            break;
        }
        query->MakeFocus();
        query->TextView()->SelectAll();
        break;
    case Search: {
        auto text = (mobile ? touchQuery : query)->Text();
        if (!*text) {
            Status("Enter a track, artist or album.");
            break;
        }
        if (!signedIn) {
            Login();
            break;
        }
        heading = text;
        Send("search", text);
        break;
    }
    case Liked:
    case Playlists:
        if (!signedIn) {
            Login();
            break;
        }
        heading = m->what == Liked ? "Liked tracks" : "Playlists";
        Send(m->what == Liked ? "liked" : "playlists");
        break;
    case Local:
        if (local.rows.empty())
            PostMessage(OpenFiles);
        else {
            ++request;
            history.clear();
            page = local;
            Render();
        }
        break;
    case Back:
        if (!history.empty()) {
            ++request;
            page = history.back();
            history.pop_back();
            Render();
        }
        break;
    case Response:
        Received(*m);
        Update();
        break;
    case SelectRow:
        PlayRow(
            mobile ? m->GetInt32("index", table->CurrentSelection()) : list->CurrentSelection());
        break;
    case Enqueue: {
        int i = list->CurrentSelection();
        if (i >= 0 && i < int(page.rows.size()) && page.rows[i].id) {
            sg_queue(queue, 9, &page.rows[i].id);
            Status("Added to queue");
            Update();
        }
        break;
    }
    case TogglePlay:
        if (playing)
            engine.paused = !engine.paused;
        else if (current.id)
            Start(current.id);
        else
            PlayRow(std::max(int32(0), list->CurrentSelection()));
        Update();
        break;
    case Previous:
        Start(engine.position > 3000000 ? Queue() : Queue(2));
        break;
    case Next:
        Start(Queue(3));
        break;
    case RepeatMode:
        repeat = (repeat + 1) % 3;
        Queue(6, repeat);
        Update();
        break;
    case Shuffle:
        shuffle = !shuffle;
        Queue(5, shuffle);
        Update();
        break;
    case Volume:
        engine.volume = mobile ? level->Value() / 10 : volume->Value();
        if (mobile)
            volume->SetValue(engine.volume);
        else
            level->SetValue(engine.volume * 10);
        break;
    case Seek:
        if (playing && duration > 0 && !source.IsEmpty()) {
            bigtime_t at = m->GetInt64("position", duration * slider->Value() / 1000);
            engine.Play(source, ++serial, std::clamp<bigtime_t>(at, 0, duration - 1));
        }
        break;
    case Ended:
    case Failure:
    case Ready:
        if (m->GetInt32("serial", -1) != serial)
            break;
        if (m->what == Ended)
            Start(Queue(4));
        else if (m->what == Failure) {
            Stop();
            Status(m->GetString("error", "Playback failed."));
        } else {
            if (current.kind == "file" || duration <= 0)
                duration = m->GetInt64("length", 0);
            std::string detail
                = page.title + "  ·  " + std::to_string(m->GetInt32("rate", 0)) + " Hz";
            Status(detail.c_str());
        }
        Update();
        break;
    default:
        BWindow::MessageReceived(m);
    }
}
