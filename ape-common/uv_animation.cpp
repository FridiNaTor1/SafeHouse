#include "uv_animation.h"

#include "fast_trig.h"
#include "material.h"

namespace ape {
namespace {

float Quantise(float value, float steps) {
    return steps == 0 ? value : float(int64_t(value * steps)) / steps;
}

}  // namespace

void UvAnimation::AddChannel(const hp::MaterialAnimation& record) {
    present_ = true;
    if (record.channel >= channels_.size()) return;

    Channel& channel = channels_[record.channel];
    if (record.speed == 0) {
        channel.mode = 3;
    } else {
        channel.speed = record.speed;
        channel.steps = record.steps;
        channel.limit = record.limit;
        channel.delayMin = record.delayMin;
        channel.delayMax = record.delayMax;
        channel.playTime = record.playTime;
        channel.pivotU = record.channel == 2 ? record.uOffset : 0;
        channel.pivotV = record.channel == 2 ? record.vOffset : 0;
        channel.mode = record.mode;
        channel.sine = channel.mode == 1 && channel.steps == 0;
    }

    // A slower V channel drives both axes of a row-major flipbook.
    Channel& u = channels_[0];
    const Channel& v = channels_[1];
    if (u.mode != 3 && v.mode != 3 && u.steps > 0 && v.steps > 0 && v.speed < u.speed) {
        grid_ = true;
        u.mode = 3;
    }
}

void UvAnimation::SetChannelValue(std::size_t channel, float value) {
    if (channel >= channels_.size()) return;
    present_ = true;
    channels_[channel].speed = 0;
    channels_[channel].value = value;
}

void UvAnimation::Channel::Advance(float dt, float (*randomUnit)()) {
    if (mode == 3) return;
    if (waiting) {
        timer -= dt;
        if (timer <= 0) {
            timer = playTime;
            waiting = false;
            phase = 0;
        }
        return;
    }
    if (playTime > 0) {
        timer -= dt;
        if (timer <= 0) {
            dt += timer;
            const float unit = randomUnit();
            waiting = true;
            timer = (delayMax - delayMin) * unit + delayMin;
            phase = 0;
        }
    }
    if (mode == 0) {
        value += speed * dt;
        if (value < 0) value += limit;
        if (value >= limit) value -= limit;
    } else if (mode == 1 && !sine) {
        value += speed * dt;
        if (value < 0) {
            speed = -speed;
            value = 0;
        }
        if (value >= limit) {
            speed = -speed;
            value = limit - 1e-5f;
        }
    } else if (mode == 1) {
        const float period = limit / speed;
        phase += dt;
        if (period < phase) phase -= period;
        value = limit * FastSin(phase / period * 2 * kPi);
    }
}

void UvAnimation::Advance(float dt, float (*randomUnit)()) {
    if (!present_) return;
    for (Channel& channel : channels_) channel.Advance(dt, randomUnit);
}

bool UvAnimation::Transform(float scaleU, float scaleV, float row0[4], float row1[4]) const {
    if (!present_) return false;
    const Channel& u = channels_[0];
    const Channel& v = channels_[1];
    const Channel& rotation = channels_[2];
    const float turn = Quantise(rotation.value, rotation.steps);
    if (turn == 0) {
        const float vFrame = v.value * v.steps;
        const float uValue = grid_ ? vFrame - float(int64_t(vFrame)) : u.value;
        row0[0] = scaleU;
        row0[1] = 0;
        row0[2] = Quantise(uValue, u.steps);
        row0[3] = Quantise(v.value, v.steps);
        row1[0] = 0;
        row1[1] = scaleV;
    } else {
        // Apply T(-pivot) R T(pivot) to row vectors.
        const float angle = turn * 2 * kPi;
        const float s = FastSin(angle), c = FastSin(angle + kPi / 2);
        const float pu = rotation.pivotU, pv = rotation.pivotV;
        row0[0] = c * scaleU;
        row0[1] = s * scaleU;
        row0[2] = pu - (pu * c - pv * s);
        row0[3] = pv - (pu * s + pv * c);
        row1[0] = -s * scaleV;
        row1[1] = c * scaleV;
    }
    row1[2] = 0;
    row1[3] = 0;
    return true;
}

}  // namespace ape
