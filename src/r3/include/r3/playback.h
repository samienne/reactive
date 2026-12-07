#pragma once

#include "source.h"

#include "r3visibility.h"

#include <functional>
#include <memory>

namespace r3
{
    /**
     * @brief Where a playing or paused track is, as plain data.
     *
     * At frame time @c anchorFrame the track was at @c anchorTrack. While
     * @c playing, track time runs @c speed times as fast as frame time;
     * speeds outside [0, 8] are clamped. With @c loop the time wraps
     * around the track, otherwise it stops at the ends.
     */
    struct Playback
    {
        bool playing = true;
        bool loop = true;
        double speed = 1.0;
        Time anchorFrame{ 0 };
        Time anchorTrack{ 0 };
    };

    /**
     * @brief The track time @p playback shows at frame time @p frame, for a
     * track from @p begin to @p end.
     *
     * Looping wraps into [begin, end); otherwise the time is clamped to
     * [begin, end]. Gives @p begin when @p end is not after it.
     */
    R3_EXPORT Time playbackTime(
            Playback const& playback,
            Time frame,
            Time begin,
            Time end);

    /**
     * @brief Whether @p playback does not loop and shows @p end at
     * @p frame, for a track from @p begin to a later @p end.
     */
    R3_EXPORT bool atEnd(
            Playback const& playback,
            Time frame,
            Time begin,
            Time end);

    /**
     * @brief @p playback playing on from where it is paused at @p frame.
     */
    R3_EXPORT Playback play(Playback playback, Time frame);

    /**
     * @brief @p playback paused at the track time it shows at @p frame.
     */
    R3_EXPORT Playback pause(
            Playback playback,
            Time frame,
            Time begin,
            Time end);

    /**
     * @brief @p playback showing @p trackTime at @p frame, playing or
     * paused as before.
     */
    R3_EXPORT Playback scrub(
            Playback playback,
            Time frame,
            Time trackTime);

    /**
     * @brief @p playback going on at @p speed from the track time it shows
     * at @p frame.
     */
    R3_EXPORT Playback setSpeed(
            Playback playback,
            Time frame,
            double speed,
            Time begin,
            Time end);

    /**
     * @brief @p playback looping or not as @p loop says, going on from the
     * track time it shows at @p frame.
     */
    R3_EXPORT Playback setLoop(
            Playback playback,
            Time frame,
            bool loop,
            Time begin,
            Time end);

    /**
     * @brief A playback that other threads change and the render thread
     * shows.
     *
     * A change waits for the next apply() and gets that frame's time.
     * Thread-safe.
     */
    class R3_EXPORT PlaybackControl
    {
    public:
        /**
         * @brief The new playback, from the current one and the frame time
         * the change takes effect at.
         */
        using Change = std::function<Playback(Playback, Time)>;

        explicit PlaybackControl(Playback playback);

        /**
         * @brief Queues @p change for the next apply().
         */
        void change(Change change);

        /**
         * @brief Applies the queued changes, in order, at frame time
         * @p frame.
         *
         * Returns whether there were any. The changes run without the lock
         * held, so a change may queue another for the next apply(). Call
         * from one thread at a time.
         */
        bool apply(Time frame);

        /**
         * @brief A source reading the applied playback.
         */
        Source<Playback> source() const;

    private:
        struct State;
        std::shared_ptr<State> state_;
    };
} // namespace r3
