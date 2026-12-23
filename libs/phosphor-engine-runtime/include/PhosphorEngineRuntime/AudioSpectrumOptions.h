// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngineRuntime/ISettings.h>

#include <PhosphorAudio/IAudioSpectrumProvider.h>

namespace PhosphorEngineRuntime {

/// Assemble the audio spectrum provider's parameter set from ISettings.
/// The provider normalizes values on apply, so numeric fields pass through
/// verbatim. Shared phosphor-audio helpers convert channel-mode strings and
/// smoothing percentages so every in-process consumer maps them identically.
/// Out-of-process consumers read the same field set over D-Bus.
inline PhosphorAudio::SpectrumOptions audioSpectrumOptionsFromSettings(const ISettings* settings)
{
    PhosphorAudio::SpectrumOptions opts;
    if (!settings) {
        return opts;
    }
    opts.barCount = settings->audioSpectrumBarCount();
    opts.framerate = settings->shaderFrameRate();
    opts.autosens = settings->audioAutosens();
    opts.sensitivity = settings->audioSensitivity();
    opts.noiseReduction = settings->audioNoiseReduction();
    opts.lowerCutoffHz = settings->audioLowerCutoffHz();
    opts.higherCutoffHz = settings->audioHigherCutoffHz();
    opts.monstercat = settings->audioMonstercat();
    opts.waves = settings->audioWaves();
    opts.channelMode = PhosphorAudio::channelModeFromString(settings->audioChannelMode());
    opts.reverse = settings->audioReverse();
    opts.extraSmoothing = PhosphorAudio::extraSmoothingFromPercent(settings->audioExtraSmoothing());
    opts.inputSource = settings->audioInputSource();
    return opts;
}

} // namespace PhosphorEngineRuntime
