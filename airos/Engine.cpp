#include "Engine.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}
#include <SoundPlayer.h>
#include <String.h>
#include <algorithm>
#include <cstring>

using Bytes = std::vector<uint8_t>;
extern bool Fragment(const char*, Bytes&, const std::atomic<bool>&);

// Single producer and consumer. No locks, allocation or I/O on the media thread.
struct Output {
    Engine& engine;
    std::atomic<bool>& cancelled;
    std::vector<float> ring;
    std::atomic<uint64_t> read { 0 }, written { 0 };
    bigtime_t base;
    int rate = 0;
    std::unique_ptr<BSoundPlayer> player;

    Output(Engine& e, std::atomic<bool>& cancel, bigtime_t start)
        : engine(e)
        , cancelled(cancel)
        , base(start)
    {
    }
    ~Output()
    {
        if (player)
            player->Stop();
    }

    static void Fill(void* cookie, void* output, size_t bytes, const media_raw_audio_format&)
    {
        auto& o = *static_cast<Output*>(cookie);
        memset(output, 0, bytes);
        if (o.cancelled || o.engine.paused)
            return;
        uint64_t at = o.read;
        size_t count = std::min<uint64_t>(bytes / sizeof(float), o.written - at);
        float gain = float(o.engine.volume) / 100;
        for (size_t i = 0; i < count; ++i)
            static_cast<float*>(output)[i] = o.ring[(at + i) % o.ring.size()] * gain;
        o.read = at + count;
        o.engine.position = o.base + (at + count) * 500000 / o.rate;
    }

    bool Open(int sampleRate)
    {
        if (player)
            return rate == sampleRate;
        rate = sampleRate;
        ring.resize(rate * 2 * 5);
        media_raw_audio_format format
            = { float(rate), 2, media_raw_audio_format::B_AUDIO_FLOAT, B_MEDIA_HOST_ENDIAN, 4096 };
        player.reset(new BSoundPlayer(&format, "Seaglass", Fill, nullptr, this));
        if (player->InitCheck() != B_OK || player->Start() != B_OK)
            return false;
        player->SetHasData(true);
        return true;
    }

    void Push(const float* samples, size_t frames)
    {
        while (frames && !cancelled) {
            uint64_t pos = written;
            size_t space = (ring.size() - (pos - read)) / 2;
            if (!space) {
                snooze(8000);
                continue;
            }
            size_t n = std::min(space, frames);
            for (size_t i = 0; i < n * 2; ++i)
                ring[(pos + i) % ring.size()] = samples[i];
            written = pos + n * 2;
            samples += n * 2;
            frames -= n;
        }
    }
};

// Feed one initialization segment and a bounded sequence of media fragments
// into a single demuxer. No loopback server, temporary files or disk cache.
struct Input {
    std::atomic<bool>& cancel;
    Bytes bytes;
    size_t cursor = 0;
    int index = 0, count = 0;
    int64 first = 1;
    BString pattern;
    AVIOContext* io = nullptr;
    AVFormatContext* format = avformat_alloc_context();
    AVDictionary* options = nullptr;
    bool failed = false;

    explicit Input(std::atomic<bool>& c)
        : cancel(c)
    {
    }
    ~Input()
    {
        avformat_close_input(&format);
        if (io) {
            av_freep(&io->buffer);
            avio_context_free(&io);
        }
        av_dict_free(&options);
    }

    static int Read(void* cookie, uint8_t* dst, int length)
    {
        auto& in = *static_cast<Input*>(cookie);
        if (in.cancel)
            return AVERROR_EXIT;
        if (in.cursor == in.bytes.size()) {
            if (in.index >= in.count)
                return AVERROR_EOF;
            BString address(in.pattern);
            address.ReplaceAll("$Number$", std::to_string(in.first + in.index++).c_str());
            in.bytes.clear();
            in.cursor = 0;
            if (!Fragment(address, in.bytes, in.cancel) || in.bytes.empty()) {
                in.failed = true;
                return AVERROR(EIO);
            }
        }
        int n = std::min<size_t>(length, in.bytes.size() - in.cursor);
        memcpy(dst, in.bytes.data() + in.cursor, n);
        in.cursor += n;
        return n;
    }

    const char* Open(const BMessage& source, bigtime_t& skip)
    {
        const char* error = "Could not open this audio format.";
        if (!format)
            return error;
        format->interrupt_callback
            = { [](void* p) -> int { return static_cast<Input*>(p)->cancel ? 1 : 0; }, this };
        const char* name = source.GetString("path", nullptr);
        av_dict_set(
            &options, "format_whitelist", "mov,mp3,wav,flac,ogg,aac,matroska,aiff,asf,ape,wv", 0);
        if (name) {
            av_dict_set(&options, "protocol_whitelist", "file", 0);
        } else if ((name = source.GetString("direct", nullptr))) {
            av_dict_set(&options, "protocol_whitelist", "https,tls,tcp", 0);
            av_dict_set(&options, "tls_verify", "1", 0);
            av_dict_set(&options, "ca_file", "/boot/system/data/ssl/CARootCertificates.pem", 0);
            av_dict_set(&options, "rw_timeout", "15000000", 0);
        } else {
            if (!Fragment(source.GetString("init", ""), bytes, cancel))
                return "Could not load the audio header.";
            if (sg_protected(bytes.data(), bytes.size()))
                return "This track is protected and cannot be played.";
            BMessage starts;
            if (source.FindMessage("starts", &starts) != B_OK)
                return error;
            count = starts.CountNames(B_ANY_TYPE);
            first = int64(source.GetDouble("first", 1));
            pattern = source.GetString("pattern", "");
            auto offset = [&](int i) {
                return bigtime_t(starts.GetDouble(std::to_string(i).c_str(), 0) * 1000000);
            };
            while (index + 1 < count && offset(index + 1) <= skip)
                ++index;
            skip -= offset(index);
            auto buf = static_cast<uint8_t*>(av_malloc(32768));
            if (!buf)
                return error;
            io = avio_alloc_context(buf, 32768, 0, this, Read, nullptr, nullptr);
            if (!io) {
                av_free(buf);
                return error;
            }
            format->pb = io;
            format->flags |= AVFMT_FLAG_CUSTOM_IO;
            av_dict_set(&options, "format_whitelist", "mov", 0);
            av_dict_set(&options, "protocol_whitelist", "", 0);
        }
        if (avformat_open_input(&format, name, nullptr, &options) < 0
            || avformat_find_stream_info(format, nullptr) < 0)
            return error;
        return nullptr;
    }
};

struct Decoder {
    AVCodecContext* codec = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    SwrContext* swr = nullptr;
    ~Decoder()
    {
        swr_free(&swr);
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&codec);
    }

    bool Decode(Input& in, Output& out, bigtime_t skip, const BMessenger& target, int32 serial)
    {
        const AVCodec* impl = nullptr;
        int stream = av_find_best_stream(in.format, AVMEDIA_TYPE_AUDIO, -1, -1, &impl, 0);
        if (stream < 0 || !packet || !frame)
            return false;
        auto track = in.format->streams[stream];
        codec = avcodec_alloc_context3(impl);
        if (!codec || avcodec_parameters_to_context(codec, track->codecpar) < 0
            || avcodec_open2(codec, impl, nullptr) < 0)
            return false;
        int rate = codec->sample_rate;
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (rate < 8000 || rate > 384000
            || swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_FLT, rate, &codec->ch_layout,
                   codec->sample_fmt, rate, 0, nullptr)
                < 0
            || swr_init(swr) < 0 || !out.Open(rate))
            return false;
        BMessage ready(Ready);
        ready.AddInt32("serial", serial);
        ready.AddInt64("length", std::max<int64>(0, in.format->duration));
        ready.AddInt32("rate", rate);
        target.SendMessage(&ready, (BHandler*)nullptr, 1000000);
        int64 discard = skip * rate / 1000000;
        bool seek
            = !in.io && skip > 0 && av_seek_frame(in.format, -1, skip, AVSEEK_FLAG_BACKWARD) >= 0;
        if (seek)
            avcodec_flush_buffers(codec);
        bool decoded = false;
        std::vector<float> samples;
        while (!in.cancel) {
            int status = av_read_frame(in.format, packet);
            bool eof = status == AVERROR_EOF;
            if (in.failed || (status < 0 && !eof))
                return false;
            if (!eof && packet->stream_index != stream) {
                av_packet_unref(packet);
                continue;
            }
            int sent = avcodec_send_packet(codec, eof ? nullptr : packet);
            av_packet_unref(packet);
            if (sent < 0)
                return false;
            while (!in.cancel) {
                int rc = avcodec_receive_frame(codec, frame);
                if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF)
                    break;
                if (rc < 0 || frame->nb_samples <= 0 || frame->nb_samples > 2000000)
                    return false;
                if (seek) {
                    auto pts = frame->best_effort_timestamp;
                    auto at = pts == AV_NOPTS_VALUE
                        ? skip
                        : av_rescale_q(pts, track->time_base, AV_TIME_BASE_Q);
                    discard = std::max<int64>(0, skip - at) * rate / 1000000;
                    seek = false;
                }
                samples.resize(frame->nb_samples * 2);
                auto dst = reinterpret_cast<uint8_t*>(samples.data());
                int n = swr_convert(swr, &dst, frame->nb_samples,
                    const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
                av_frame_unref(frame);
                if (n < 0)
                    return false;
                int drop = std::min<int64>(discard, n);
                discard -= drop;
                out.Push(samples.data() + 2 * drop, n - drop);
                decoded = true;
            }
            if (eof)
                return decoded;
        }
        return false;
    }
};

void Engine::Run(const BMessage& source, int32 serial, bigtime_t start, Job& job)
{
    auto& cancel = job.cancelled;
    Output out(*this, cancel, start);
    Input input(cancel);
    Decoder decoder;
    const char* error = input.Open(source, start);
    if (!error && !cancel && !decoder.Decode(input, out, start, target, serial))
        error = input.failed ? "Stream interrupted. Press Play to retry."
                             : "Cannot decode audio or open the audio output.";
    while (!cancel && !error && out.read != out.written)
        snooze(10000);
    if (cancel)
        return;
    if (!error)
        snooze(70000);
    BMessage m(error ? Failure : Ended);
    m.AddInt32("serial", serial);
    if (error)
        m.AddString("error", error);
    target.SendMessage(&m, (BHandler*)nullptr, 1000000);
}
void Engine::Stop()
{
    for (auto& job : jobs)
        job->cancelled = true;
    for (auto it = jobs.begin(); it != jobs.end();) {
        if (!(*it)->done) {
            ++it;
            continue;
        }
        (*it)->thread.join();
        it = jobs.erase(it);
    }
}

Engine::~Engine()
{
    Stop();
    for (auto& job : jobs)
        job->thread.join();
}

void Engine::Play(const BMessage& source, int32 serial, bigtime_t start)
{
    Stop();
    position = start;
    jobs.emplace_back(new Job);
    auto job = jobs.back().get();
    job->thread = std::thread([=, this] {
        Run(source, serial, start, *job);
        job->done = true;
    });
}
