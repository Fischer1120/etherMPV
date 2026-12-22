#pragma once

// Sample mpv's cumulative counters once a second. Require two *consecutive*
// real-time playback intervals, even when starting at a non-zero timestamp.
// The first sample only establishes a baseline, ignoring any startup drops.
class FramePacing
{
public:
    bool sample(double position, double speed, int renderDrops, int decodeDrops)
    {
        if (position < 0 || speed <= 0 || renderDrops < 0 || decodeDrops < 0) {
            reset();
            return false;
        }
        const auto elapsed = (position - lastPosition_) / speed;
        const bool late = lastPosition_ >= 0 && elapsed >= 0.7 && elapsed <= 1.3
            && decodeDrops == decoder_ && renderDrops > renderer_;
        const bool sustained = late && lastLate_;
        lastLate_ = late;
        lastPosition_ = position;
        renderer_ = renderDrops;
        decoder_ = decodeDrops;
        if (sustained)
            reset(); // Ignore the transition to a new pipeline on the next tick.
        return sustained;
    }

    void reset() { *this = {}; }

private:
    double lastPosition_ = -1;
    int renderer_ = 0;
    int decoder_ = 0;
    bool lastLate_ = false;
};
