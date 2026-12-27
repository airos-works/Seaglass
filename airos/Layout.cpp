#include "Player.h"
#include <AppFileInfo.h>
#include <CardLayout.h>
#include <IconView.h>
#include <LayoutBuilder.h>
#include <MenuBar.h>
#include <Resources.h>

using namespace BMobileKit;

static BStringView* Label(const char* name, const char* text = " ")
{
    auto v = new BStringView(name, text);
    v->SetExplicitMinSize(BSize(10, B_SIZE_UNSET));
    v->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    v->SetTruncation(B_TRUNCATE_END);
    return v;
}

BView* Player::Welcome(bool touch)
{
    auto root = new BGroupView(B_VERTICAL);
    auto mark = new IconView((icon_size)80);
    size_t size = 0;
    auto data = static_cast<const uint8*>(
        BApplication::AppResources()->LoadResource(B_VECTOR_ICON_TYPE, "BEOS:ICON", &size));
    if (data)
        mark->SetIcon(data, size, (icon_size)80);
    auto title = new BStringView("welcome", "Listen with Seaglass");
    BFont font(be_bold_font);
    font.SetSize(font.Size() * 1.4);
    title->SetFont(&font);
    title->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    title->SetAlignment(B_ALIGN_CENTER);
    auto info = new BStringView("guide", "Sign in to TIDAL or open audio files.");
    info->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    info->SetAlignment(B_ALIGN_CENTER);
    auto form = (touch ? mobileClient : desktopClient).Create(touch);
    form->SetExplicitMaxSize(BSize(400, B_SIZE_UNSET));
    form->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_VERTICAL_CENTER));
    auto note = new BStringView("privacy", "App credentials clear on sign-out or exit.");
    note->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    note->SetAlignment(B_ALIGN_CENTER);
    BControl* connect = touch
        ? static_cast<BControl*>(new MetalButton("connect", "Sign in…", new BMessage(Account)))
        : new BButton("connect", "Sign in…", new BMessage(Account));
    BControl* open = touch
        ? static_cast<BControl*>(new MetalButton("files", "Open files…", new BMessage(OpenFiles)))
        : new BButton("files", "Open files…", new BMessage(OpenFiles));
    if (touch)
        static_cast<MetalButton*>(connect)->SetProminent(true);
    BLayoutBuilder::Group<>(root)
        .SetInsets(B_USE_WINDOW_INSETS)
        .AddGlue()
        .AddGroup(B_HORIZONTAL)
        .AddGlue()
        .Add(mark)
        .AddGlue()
        .End()
        .Add(title)
        .Add(info)
        .Add(form)
        .Add(note)
        .AddGroup(B_HORIZONTAL)
        .AddGlue()
        .Add(connect)
        .Add(open)
        .AddGlue()
        .End()
        .AddGlue();
    root->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    return root;
}

BView* Player::Desktop()
{
    auto root = new BGroupView(B_VERTICAL, 0);
    auto menu = new BMenuBar("menus");
    auto app = new BMenu("Seaglass");
    auto music = new BMenu("Playback");
    auto library = new BMenu("Library");
    auto item = [](BMenu* menu, const char* label, uint32 what, char shortcut = 0) {
        auto it = new BMenuItem(label, new BMessage(what), shortcut);
        menu->AddItem(it);
        return it;
    };
    item(app, "Open files…", OpenFiles, 'O');
    accountItem = item(app, "Sign in…", Account);
    app->AddSeparatorItem();
    item(app, "About Seaglass…", ShowInfo);
    item(app, "Quit", B_QUIT_REQUESTED, 'Q');
    item(library, "Search", Find, 'F');
    item(library, "Liked tracks", Liked, 'L');
    item(library, "Playlists", Playlists);
    item(library, "Local files", Local);
    playItem = item(music, "Play", TogglePlay, 'P');
    prevItem = item(music, "Previous", Previous, B_LEFT_ARROW);
    nextItem = item(music, "Next", Next, B_RIGHT_ARROW);
    music->AddSeparatorItem();
    addItem = item(music, "Add to queue", Enqueue, 'E');
    shuffleItem = item(music, "Shuffle", Shuffle, 'S');
    repeatItem = item(music, "Repeat", RepeatMode, 'R');
    menu->AddItem(app);
    menu->AddItem(library);
    menu->AddItem(music);

    back = new BButton("back", "Back", new BMessage(Back));
    query = new BTextControl("search", "Music", "", new BMessage(Search));
    query->SetExplicitMinSize(BSize(140, B_SIZE_UNSET));
    query->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    account = new BButton("account", "Sign in…", new BMessage(Account));
    auto tools = new BGroupView(B_HORIZONTAL);
    toolbar = tools;
    BLayoutBuilder::Group<>(tools)
        .Add(back)
        .Add(query, 1)
        .Add(new BButton("submit", "Search", new BMessage(Search)))
        .Add(account);
    list = new BListView("tracks");
    list->SetInvocationMessage(new BMessage(SelectRow));
    list->SetSelectionMessage(new BMessage(Pick));
    desktopCards = new BCardView("library");
    desktopCards->AddChild(Welcome(false));
    desktopCards->AddChild(new BScrollView("results", list, 0, false, true));
    auto empty = new BStringView("empty", "No results. Try another search.");
    empty->SetAlignment(B_ALIGN_CENTER);
    empty->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    desktopCards->AddChild(empty);
    status = Label("status");
    now = Label("now playing");
    now->SetFont(be_bold_font);
    elapsed = new BStringView("elapsed", "0:00");
    remaining = new BStringView("duration", "0:00");
    slider = new PositionSlider("position", nullptr, new BMessage(Seek), 0, 1000, B_HORIZONTAL);
    volume = new BSlider("volume", "Volume", new BMessage(Volume), 0, 100, B_HORIZONTAL);
    volume->SetModificationMessage(new BMessage(Volume));
    volume->SetValue(80);
    volume->SetExplicitMinSize(BSize(88, B_SIZE_UNSET));
    volume->SetExplicitPreferredSize(BSize(110, B_SIZE_UNSET));
    prev = new BButton("previous", "Previous", new BMessage(Previous));
    play = new BButton("play", "Play", new BMessage(TogglePlay));
    next = new BButton("next", "Next", new BMessage(Next));
    auto controls = new BGroupView(B_VERTICAL, B_USE_HALF_ITEM_SPACING);
    desktopControls = controls;
    BLayoutBuilder::Group<>(controls)
        .Add(now)
        .AddGroup(B_HORIZONTAL)
        .Add(elapsed)
        .Add(slider, 1)
        .Add(remaining)
        .End()
        .AddGroup(B_HORIZONTAL)
        .Add(prev)
        .Add(play)
        .Add(next)
        .AddGlue()
        .Add(volume)
        .End();
    BLayoutBuilder::Group<>(root)
        .Add(menu)
        .AddGroup(B_VERTICAL, B_USE_DEFAULT_SPACING, 1)
        .SetInsets(B_USE_WINDOW_INSETS)
        .Add(tools)
        .Add(desktopCards, 1)
        .Add(status)
        .Add(controls)
        .End();
    root->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    return root;
}

BView* Player::Mobile()
{
    auto root = new BGroupView(B_VERTICAL, 0);
    auto top = new MetalBar("browse");
    touchBar = top;
    touchBack
        = new MetalButton("back", nullptr, new BMessage(Back), B_PLAIN_BUTTON, B_GLYPH_ARROW_BACK);
    touchBack->SetAccessibleName("Back");
    touchQuery = TextField("search", nullptr, "", new BMessage(Search));
    touchQuery->SetExplicitMinSize(BSize(TargetSize(), TargetSize()));
    more = new MetalButton("actions", "Actions", new BMessage(More));
    auto search
        = new MetalButton("submit", nullptr, new BMessage(Search), B_PLAIN_BUTTON, B_GLYPH_SEARCH);
    search->SetAccessibleName("Search");
    BLayoutBuilder::Group<>(top).Add(touchBack).Add(touchQuery, 1).Add(search).Add(more);
    table = new TableView("music");
    mobileCards = new BCardView("library");
    mobileCards->AddChild(Welcome(true));
    mobileCards->AddChild(Scroll("results", table));
    auto empty = new EmptyState(B_GLYPH_SEARCH, "No results", "Try another search.");
    empty->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    mobileCards->AddChild(empty);
    touchStatus = Label("status");
    touchStatus->SetAlignment(B_ALIGN_CENTER);
    display = new NowPlayingDisplay("now playing");
    display->SetMessage(NowPlayingDisplay::B_DISPLAY_SEEK, new BMessage(Seek));
    display->SetMessage(NowPlayingDisplay::B_DISPLAY_REPEAT, new BMessage(RepeatMode));
    display->SetMessage(NowPlayingDisplay::B_DISPLAY_SHUFFLE, new BMessage(Shuffle));
    display->SetTarget(BMessenger(this));
    auto bottom = new MetalBar("transport", B_MOBILE_BOTTOM_BAR);
    auto action = [](const char* label, Glyph glyph, uint32 what) {
        auto b = new MetalButton(label, nullptr, new BMessage(what), B_ROUNDED_BUTTON, glyph);
        b->SetAccessibleName(label);
        return b;
    };
    touchPrev = action("Previous", B_GLYPH_PREVIOUS, Previous);
    touchPlay = action("Play", B_GLYPH_PLAY, TogglePlay);
    touchPlay->SetProminent(true);
    touchNext = action("Next", B_GLYPH_NEXT, Next);
    level = new MetalSlider("volume", new BMessage(Volume));
    level->SetValue(800);
    level->SetModificationMessage(new BMessage(Volume));
    BLayoutBuilder::Group<>(bottom)
        .AddGlue()
        .Add(touchPrev)
        .Add(touchPlay)
        .Add(touchNext)
        .Add(level, 1)
        .AddGlue();
    auto controls = new BGroupView(B_VERTICAL, 0);
    mobileControls = controls;
    BLayoutBuilder::Group<>(controls).Add(display).Add(bottom);
    BLayoutBuilder::Group<>(root).Add(top).Add(mobileCards, 1).Add(touchStatus).Add(controls);
    root->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    return root;
}

void Player::LayoutMode()
{
    if (!presentation || !presentation->IsMobile())
        return;
    bool compact = IsCompactWidth(Bounds().Width() + 1);
    bool hideLevel = Bounds().Width() < 8 * TargetSize();
    if (hideLevel != level->IsHidden(level)) {
        if (hideLevel)
            level->Hide();
        else
            level->Show();
    }
    const char* label = compact ? "More" : "Actions";
    if (strcmp(label, more->Label()))
        more->SetLabel(label);
}

void Player::FrameResized(float w, float h)
{
    BWindow::FrameResized(w, h);
    LayoutMode();
}
