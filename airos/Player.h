#pragma once
#include "Engine.h"
#include <MobileKit.h>
#include <CardView.h>
#include <FilePanel.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <map>

enum {
    OpenFiles = 'sOpn',
    Account = 'sAcc',
    Begin = 'sBeg',
    Finish = 'sFin',
    Search = 'sSea',
    Liked = 'sLik',
    Playlists = 'sPls',
    Back = 'sBck',
    SelectRow = 'sRow',
    TogglePlay = 'sTog',
    Previous = 'sPrv',
    Next = 'sNxt',
    Seek = 'sSee',
    Volume = 'sVol',
    Shuffle = 'sShu',
    RepeatMode = 'sRep',
    Tick = 'sTic',
    More = 'sMor',
    Enqueue = 'sAdd',
    ShowInfo = 'sInf',
    Pick = 'sPik',
    Local = 'sLoc',
    Find = 'sFnd'
};

struct Row {
    std::string kind, key, title, artist, album;
    bigtime_t duration = 0;
    uint64_t id = 0;
};
struct Page {
    std::string title;
    std::vector<Row> rows;
    int selection = -1;
};

class PositionSlider : public BSlider {
public:
    using BSlider::BSlider;
    bool Tracking() const { return IsTracking(); }
};

struct ClientFields {
    BTextControl *id, *secret, *callback;
    BView* Create(bool mobile);
    void CopyFrom(const ClientFields& from);
    void Clear();
};

class Player : public BWindow {
public:
    Player();
    ~Player() override;
    void MessageReceived(BMessage*) override;
    void FrameResized(float, float) override;

private:
    BView* Desktop();
    BView* Mobile();
    BView* Welcome(bool);
    void LayoutMode();
    void Status(const char*);
    void Update();
    void Progress();
    void Render();
    void Login();
    void Send(const char*, const std::string& arg = "", const BMessage* settings = nullptr);
    void Received(BMessage&);
    void Files(BMessage*);
    void PlayRow(int);
    void Start(uint64_t id);
    void Stop();
    uint64_t Queue(int op = 0, size_t index = 0) { return sg_queue(queue, op, nullptr, 0, index); }

    Engine engine;
    Service* service;
    void* queue = sg_new_queue();
    std::unique_ptr<BMobileKit::TouchPresentation> presentation;
    std::unique_ptr<BFilePanel> panel;
    std::unique_ptr<BMessageRunner> timer;
    ClientFields desktopClient, mobileClient;
    BMessenger login;
    int32 request = 0, serial = 0, loginRequest = -1;
    bool signedIn = false, playing = false, shuffle = false;
    int repeat = 0;
    uint64_t localId = 1ULL << 63;
    std::map<uint64_t, Row> tracks;
    Page page, local;
    std::vector<Page> history;
    Row current;
    BMessage source;
    bigtime_t duration = 0;
    std::string heading;
    BCardView *desktopCards, *mobileCards;
    BStringView *status, *touchStatus, *now, *elapsed, *remaining;
    BListView* list;
    BTextControl *query, *touchQuery;
    BButton *play, *prev, *next, *back, *account;
    PositionSlider* slider;
    BSlider* volume;
    BMenuItem *playItem, *nextItem, *prevItem, *shuffleItem, *repeatItem, *addItem, *accountItem;
    BMobileKit::TableView* table;
    BMobileKit::MetalButton *touchPlay, *touchPrev, *touchNext, *touchBack, *more;
    BMobileKit::NowPlayingDisplay* display;
    BMobileKit::MetalSlider* level;
    BView *desktopControls, *mobileControls, *toolbar, *touchBar;
};
