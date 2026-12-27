#pragma once
#include <Looper.h>
#include <memory>
#include <Message.h>
#include <Messenger.h>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

extern "C" {
void* sg_new_queue();
void sg_drop_queue(void*);
uint64_t sg_queue(void*, int, const uint64_t* = nullptr, size_t = 0, size_t = 0);
bool sg_protected(const void*, size_t);
char* sg_call(const char*, const char*, const char*, const char*);
void sg_free(char*);
}

enum { Request = 'sgRq', Response = 'sgRs', Ended = 'sgEn', Failure = 'sgEr', Ready = 'sgRd' };
class Engine {
public:
    explicit Engine(BMessenger target)
        : target(target)
    {
    }
    ~Engine();
    void Play(const BMessage& source, int32 serial, bigtime_t start);
    void Stop();
    std::atomic<bool> paused { false };
    std::atomic<int> volume { 80 };
    std::atomic<bigtime_t> position { 0 };

private:
    struct Job {
        std::atomic<bool> cancelled { false }, done { false };
        std::thread thread;
    };
    std::vector<std::unique_ptr<Job>> jobs;
    BMessenger target;
    void Run(const BMessage&, int32, bigtime_t, Job&);
};

class Service : public BLooper {
public:
    explicit Service(BMessenger to)
        : BLooper("Seaglass service")
        , target(to)
    {
    }
    void MessageReceived(BMessage*) override;

private:
    BMessenger target;
};
