// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace PhosphorPlacementSettings {

/// Q_PROPERTY surface for the "General" settings page.
///
/// Owns the CONSTANT bounds of the Shader Effects and Audio Spectrum
/// sliders with a one-shot `cavaAvailable` probe, plus the snap-side
/// window-filtering bounds that the shared WindowFilterCard reads. The
/// decoration-side and animation-side filtering bounds come from the page
/// data of the pages that host them (windowAppearancePageEntries,
/// animationsGeneralPageEntries), and the stagger and minimum-distance bounds
/// from the `animationConstants` part of Animations > General.
///
/// The Rendering section is an extension of the host on this page.
///
/// Import/export of the full config stays on SettingsTransfer — those are
/// top-level app actions that touch every page, not a "General" concern.
///
/// It is the `general` part of the General page, which is a ConfigPage with
/// the page data generalPageEntries(). It holds no staged state. Value-based
/// dirty tracking for General flows through the pageOwnedConfigKeys manifest
/// (pages/pagetopology.cpp), with the SettingsSession
/// meta-object NOTIFY loop attributing edits to the active page.
class GeneralPageController : public QObject
{
    Q_OBJECT

    // Shader Effects + Audio Spectrum slider bounds. Frame rate and the
    // audio spectrum drive every shader category, so these cards live on the
    // General page. Live values bind directly via `appSettings.X`.
    Q_PROPERTY(int shaderFrameRateMin READ shaderFrameRateMin CONSTANT)
    Q_PROPERTY(int shaderFrameRateMax READ shaderFrameRateMax CONSTANT)
    Q_PROPERTY(int audioSpectrumBarCountMin READ audioSpectrumBarCountMin CONSTANT)
    Q_PROPERTY(int audioSpectrumBarCountMax READ audioSpectrumBarCountMax CONSTANT)
    Q_PROPERTY(int audioSensitivityMin READ audioSensitivityMin CONSTANT)
    Q_PROPERTY(int audioSensitivityMax READ audioSensitivityMax CONSTANT)
    Q_PROPERTY(int audioNoiseReductionMin READ audioNoiseReductionMin CONSTANT)
    Q_PROPERTY(int audioNoiseReductionMax READ audioNoiseReductionMax CONSTANT)
    Q_PROPERTY(int audioLowerCutoffHzMin READ audioLowerCutoffHzMin CONSTANT)
    Q_PROPERTY(int audioLowerCutoffHzMax READ audioLowerCutoffHzMax CONSTANT)
    Q_PROPERTY(int audioHigherCutoffHzMin READ audioHigherCutoffHzMin CONSTANT)
    Q_PROPERTY(int audioHigherCutoffHzMax READ audioHigherCutoffHzMax CONSTANT)
    Q_PROPERTY(int audioExtraSmoothingMin READ audioExtraSmoothingMin CONSTANT)
    Q_PROPERTY(int audioExtraSmoothingMax READ audioExtraSmoothingMax CONSTANT)
    // Whether the cava executable was on PATH when this controller was built.
    // Probed once: installing cava mid-session shows up after a restart.
    Q_PROPERTY(bool cavaAvailable READ cavaAvailable CONSTANT)

    // Window-filtering SpinBox bounds — bound from the schema, NOT from
    // QML literals, so the SpinBox visible range always tracks the
    // schema-allowed range. A user value persisted at the high end of
    // the schema range (e.g. 1500 px when the schema allows 0–2000)
    // would otherwise silently truncate when the SpinBox clamped the
    // bound `value` to the QML literal. GeneralPage's "Window filtering"
    // card binds through these.
    Q_PROPERTY(int minimumWindowWidthMin READ minimumWindowWidthMin CONSTANT)
    Q_PROPERTY(int minimumWindowWidthMax READ minimumWindowWidthMax CONSTANT)
    Q_PROPERTY(int minimumWindowHeightMin READ minimumWindowHeightMin CONSTANT)
    Q_PROPERTY(int minimumWindowHeightMax READ minimumWindowHeightMax CONSTANT)

public:
    explicit GeneralPageController(QObject* parent = nullptr);

    int shaderFrameRateMin() const
    {
        return ConfigDefaults::shaderFrameRateMin();
    }
    int shaderFrameRateMax() const
    {
        return ConfigDefaults::shaderFrameRateMax();
    }
    int audioSpectrumBarCountMin() const
    {
        return ConfigDefaults::audioSpectrumBarCountMin();
    }
    int audioSpectrumBarCountMax() const
    {
        return ConfigDefaults::audioSpectrumBarCountMax();
    }
    int audioSensitivityMin() const
    {
        return ConfigDefaults::audioSensitivityMin();
    }
    int audioSensitivityMax() const
    {
        return ConfigDefaults::audioSensitivityMax();
    }
    int audioNoiseReductionMin() const
    {
        return ConfigDefaults::audioNoiseReductionMin();
    }
    int audioNoiseReductionMax() const
    {
        return ConfigDefaults::audioNoiseReductionMax();
    }
    int audioLowerCutoffHzMin() const
    {
        return ConfigDefaults::audioLowerCutoffHzMin();
    }
    int audioLowerCutoffHzMax() const
    {
        return ConfigDefaults::audioLowerCutoffHzMax();
    }
    int audioHigherCutoffHzMin() const
    {
        return ConfigDefaults::audioHigherCutoffHzMin();
    }
    int audioHigherCutoffHzMax() const
    {
        return ConfigDefaults::audioHigherCutoffHzMax();
    }
    int audioExtraSmoothingMin() const
    {
        return ConfigDefaults::audioExtraSmoothingMin();
    }
    int audioExtraSmoothingMax() const
    {
        return ConfigDefaults::audioExtraSmoothingMax();
    }
    bool cavaAvailable() const
    {
        return m_cavaAvailable;
    }

    int minimumWindowWidthMin() const
    {
        return ConfigDefaults::minimumWindowWidthMin();
    }
    int minimumWindowWidthMax() const
    {
        return ConfigDefaults::minimumWindowWidthMax();
    }
    int minimumWindowHeightMin() const
    {
        return ConfigDefaults::minimumWindowHeightMin();
    }
    int minimumWindowHeightMax() const
    {
        return ConfigDefaults::minimumWindowHeightMax();
    }

private:
    /// cava executable lookup, done once at construction.
    bool m_cavaAvailable = false;
};

} // namespace PhosphorPlacementSettings
