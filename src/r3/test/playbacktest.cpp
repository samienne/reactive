#include <r3/playback.h>

#include <gtest/gtest.h>

#include <stdexcept>

using namespace r3;

namespace
{
    Time const begin(1000000);
    Time const end(3000000);

    Playback paused(Time track)
    {
        Playback playback;
        playback.playing = false;
        playback.anchorTrack = track;
        return playback;
    }

    Playback playingFrom(Time frame, Time track)
    {
        Playback playback;
        playback.anchorFrame = frame;
        playback.anchorTrack = track;
        return playback;
    }
} // anonymous namespace

TEST(R3Playback, pausedShowsAnchor)
{
    Playback const playback = paused(Time(1500000));

    EXPECT_EQ(Time(1500000), playbackTime(playback, Time(0), begin, end));
    EXPECT_EQ(
            Time(1500000),
            playbackTime(playback, Time(9000000), begin, end));
}

TEST(R3Playback, playingAdvancesBySpeed)
{
    Playback playback = playingFrom(Time(100), begin);
    playback.speed = 0.5;

    EXPECT_EQ(
            Time(1500000),
            playbackTime(playback, Time(1000100), begin, end));
}

TEST(R3Playback, loopWrapsIntoTrack)
{
    Playback const playback = playingFrom(Time(0), begin);

    EXPECT_EQ(begin, playbackTime(playback, Time(2000000), begin, end));
    EXPECT_EQ(
            Time(1500000),
            playbackTime(playback, Time(2500000), begin, end));
    EXPECT_EQ(
            Time(2500000),
            playbackTime(playback, Time(-500000), begin, end));
}

TEST(R3Playback, withoutLoopClampsToEnds)
{
    Playback playback = playingFrom(Time(0), begin);
    playback.loop = false;

    EXPECT_EQ(end, playbackTime(playback, Time(5000000), begin, end));
    EXPECT_EQ(begin, playbackTime(playback, Time(-5000000), begin, end));
}

TEST(R3Playback, emptyRangeGivesBegin)
{
    Playback const playback = playingFrom(Time(0), Time(77));

    EXPECT_EQ(begin, playbackTime(playback, Time(500), begin, begin));
}

TEST(R3Playback, pauseAndPlayDoNotJump)
{
    Playback const playing = playingFrom(Time(0), begin);
    Time const frame(700000);
    Time const before = playbackTime(playing, frame, begin, end);

    Playback const paused = pause(playing, frame, begin, end);
    EXPECT_FALSE(paused.playing);
    EXPECT_EQ(before, playbackTime(paused, frame, begin, end));
    EXPECT_EQ(before, playbackTime(paused, Time(5000000), begin, end));

    Time const later(5000000);
    Playback const resumed = play(paused, later);
    EXPECT_TRUE(resumed.playing);
    EXPECT_EQ(before, playbackTime(resumed, later, begin, end));
    EXPECT_EQ(
            before + Time(100000),
            playbackTime(resumed, later + Time(100000), begin, end));
}

TEST(R3Playback, playWhilePlayingKeepsAnchor)
{
    Playback const playing = playingFrom(Time(0), begin);
    Playback const again = play(playing, Time(500000));

    EXPECT_EQ(
            playbackTime(playing, Time(600000), begin, end),
            playbackTime(again, Time(600000), begin, end));
}

TEST(R3Playback, setSpeedDoesNotJump)
{
    Playback const playing = playingFrom(Time(0), begin);
    Time const frame(1500000);
    Time const before = playbackTime(playing, frame, begin, end);

    Playback const faster = setSpeed(playing, frame, 2.0, begin, end);
    EXPECT_EQ(before, playbackTime(faster, frame, begin, end));
    EXPECT_EQ(
            before + Time(200000),
            playbackTime(faster, frame + Time(100000), begin, end));
}

TEST(R3Playback, speedIsClamped)
{
    Playback const playing = playingFrom(Time(0), begin);

    EXPECT_EQ(8.0, setSpeed(playing, Time(0), 20.0, begin, end).speed);
    EXPECT_EQ(0.0, setSpeed(playing, Time(0), -1.0, begin, end).speed);

    Playback fast = playing;
    fast.speed = 100.0;
    fast.loop = false;
    EXPECT_EQ(
            begin + Time(800000),
            playbackTime(fast, Time(100000), begin, end));
}

TEST(R3Playback, scrubShowsTrackTimeAndKeepsPlaying)
{
    Playback const playing = playingFrom(Time(0), begin);
    Playback const scrubbed = scrub(playing, Time(400000), Time(2200000));

    EXPECT_TRUE(scrubbed.playing);
    EXPECT_EQ(
            Time(2200000),
            playbackTime(scrubbed, Time(400000), begin, end));
    EXPECT_EQ(
            Time(2300000),
            playbackTime(scrubbed, Time(500000), begin, end));

    Playback const still = scrub(paused(begin), Time(400000), Time(2200000));
    EXPECT_EQ(
            Time(2200000),
            playbackTime(still, Time(900000), begin, end));
}

TEST(R3Playback, setLoopDoesNotJump)
{
    Playback const playing = playingFrom(Time(0), begin);
    Time const frame(4700000);
    Time const before = playbackTime(playing, frame, begin, end);

    Playback const once = setLoop(playing, frame, false, begin, end);
    EXPECT_FALSE(once.loop);
    EXPECT_EQ(before, playbackTime(once, frame, begin, end));
    EXPECT_EQ(
            before + Time(100000),
            playbackTime(once, frame + Time(100000), begin, end));

    Time const later(9000000);
    Time const atEnd = playbackTime(once, later, begin, end);
    EXPECT_EQ(end, atEnd);
    Playback const looping = setLoop(once, later, true, begin, end);
    EXPECT_EQ(begin, playbackTime(looping, later, begin, end));
    EXPECT_EQ(
            begin + Time(100000),
            playbackTime(looping, later + Time(100000), begin, end));
}

TEST(R3PlaybackControl, changesTakeTheApplyingFrameTime)
{
    PlaybackControl control(paused(Time(1500000)));
    Source<Playback> const source = control.source();
    control.change([](Playback p, Time frame)
            {
                return play(p, frame);
            });

    EXPECT_FALSE(source.read(Time(0)).playing);

    Time const frame(9000000);
    EXPECT_TRUE(control.apply(frame));
    Playback const playing = source.read(frame);
    EXPECT_TRUE(playing.playing);
    EXPECT_EQ(Time(1500000), playbackTime(playing, frame, begin, end));
    EXPECT_EQ(
            Time(1600000),
            playbackTime(playing, frame + Time(100000), begin, end));
}

TEST(R3PlaybackControl, appliesChangesInOrderOnce)
{
    PlaybackControl control(paused(begin));
    control.change([](Playback p, Time frame)
            {
                return scrub(p, frame, Time(2000000));
            });
    control.change([](Playback p, Time frame)
            {
                return setSpeed(p, frame, 2.0, begin, end);
            });

    EXPECT_TRUE(control.apply(Time(100)));
    EXPECT_FALSE(control.apply(Time(200)));
    Playback const playback = control.source().read(Time(200));
    EXPECT_EQ(2.0, playback.speed);
    EXPECT_EQ(Time(2000000), playback.anchorTrack);
}

TEST(R3Playback, atEndOnlyWithoutLoopAtTheEnd)
{
    Playback once = playingFrom(Time(0), begin);
    once.loop = false;
    EXPECT_FALSE(atEnd(once, Time(1999999), begin, end));
    EXPECT_TRUE(atEnd(once, Time(2000000), begin, end));
    EXPECT_TRUE(atEnd(once, Time(5000000), begin, end));

    Playback looping = once;
    looping.loop = true;
    EXPECT_FALSE(atEnd(looping, Time(5000000), begin, end));

    Playback pausedAtEnd = paused(end);
    pausedAtEnd.loop = false;
    EXPECT_TRUE(atEnd(pausedAtEnd, Time(0), begin, end));
    EXPECT_FALSE(atEnd(pausedAtEnd, Time(0), begin, begin));
}

TEST(R3PlaybackControl, aChangeMayQueueAnotherForTheNextApply)
{
    PlaybackControl control(paused(begin));
    control.change([&control](Playback p, Time frame)
            {
                control.change([](Playback q, Time later)
                    {
                        return scrub(q, later, Time(2500000));
                    });
                return scrub(p, frame, Time(2000000));
            });

    EXPECT_TRUE(control.apply(Time(100)));
    EXPECT_EQ(Time(2000000), control.source().read(Time(100)).anchorTrack);
    EXPECT_TRUE(control.apply(Time(200)));
    EXPECT_EQ(Time(2500000), control.source().read(Time(200)).anchorTrack);
}

TEST(R3PlaybackControl, aThrowingChangeDropsItsBatch)
{
    PlaybackControl control(paused(begin));
    int calls = 0;
    control.change([&calls](Playback p, Time frame)
            {
                ++calls;
                return scrub(p, frame, Time(2000000));
            });
    control.change([](Playback, Time) -> Playback
            {
                throw std::runtime_error("change failed");
            });

    EXPECT_THROW(control.apply(Time(100)), std::runtime_error);
    EXPECT_FALSE(control.apply(Time(200)));
    EXPECT_EQ(1, calls);
    EXPECT_EQ(begin, control.source().read(Time(200)).anchorTrack);
}
