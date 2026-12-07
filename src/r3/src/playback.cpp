#include "r3/playback.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>
#include <vector>

namespace r3
{

namespace
{
    double clampSpeed(double speed)
    {
        if (!(speed > 0.0))
        {
            return 0.0;
        }
        return std::min(speed, 8.0);
    }

    Playback anchoredAt(
            Playback playback,
            Time frame,
            Time begin,
            Time end)
    {
        playback.anchorTrack = playbackTime(playback, frame, begin, end);
        playback.anchorFrame = frame;
        return playback;
    }
} // anonymous namespace

Time playbackTime(
        Playback const& playback,
        Time frame,
        Time begin,
        Time end)
{
    if (end <= begin)
    {
        return begin;
    }

    Time time = playback.anchorTrack;
    if (playback.playing)
    {
        double const elapsed = static_cast<double>(
                (frame - playback.anchorFrame).count());
        time += Time(std::llround(clampSpeed(playback.speed) * elapsed));
    }

    if (!playback.loop)
    {
        return std::clamp(time, begin, end);
    }

    Time const length = end - begin;
    Time offset = (time - begin) % length;
    if (offset < Time(0))
    {
        offset += length;
    }
    return begin + offset;
}

bool atEnd(Playback const& playback, Time frame, Time begin, Time end)
{
    return !playback.loop
        && end > begin
        && playbackTime(playback, frame, begin, end) >= end;
}

Playback play(Playback playback, Time frame)
{
    if (!playback.playing)
    {
        playback.playing = true;
        playback.anchorFrame = frame;
    }
    return playback;
}

Playback pause(Playback playback, Time frame, Time begin, Time end)
{
    playback = anchoredAt(playback, frame, begin, end);
    playback.playing = false;
    return playback;
}

Playback scrub(Playback playback, Time frame, Time trackTime)
{
    playback.anchorFrame = frame;
    playback.anchorTrack = trackTime;
    return playback;
}

Playback setSpeed(
        Playback playback,
        Time frame,
        double speed,
        Time begin,
        Time end)
{
    playback = anchoredAt(playback, frame, begin, end);
    playback.speed = clampSpeed(speed);
    return playback;
}

Playback setLoop(
        Playback playback,
        Time frame,
        bool loop,
        Time begin,
        Time end)
{
    playback = anchoredAt(playback, frame, begin, end);
    playback.loop = loop;
    return playback;
}

struct PlaybackControl::State
{
    explicit State(Playback playback) :
        current(playback),
        source(playback)
    {
    }

    std::mutex mutex;
    std::vector<Change> pending;
    Playback current;
    MutableSource<Playback> source;
};

PlaybackControl::PlaybackControl(Playback playback) :
    state_(std::make_shared<State>(playback))
{
}

void PlaybackControl::change(Change change)
{
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->pending.push_back(std::move(change));
}

bool PlaybackControl::apply(Time frame)
{
    std::vector<Change> changes;
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        changes.swap(state_->pending);
    }
    if (changes.empty())
    {
        return false;
    }
    Playback playback = state_->current;
    for (Change const& change : changes)
    {
        playback = change(playback, frame);
    }
    state_->current = playback;
    state_->source.set(playback);
    return true;
}

Source<Playback> PlaybackControl::source() const
{
    return state_->source.source();
}

} // namespace r3
