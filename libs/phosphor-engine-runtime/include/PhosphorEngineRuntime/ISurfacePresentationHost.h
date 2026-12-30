// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <PhosphorEngineRuntime/DmabufThumbnail.h>

#include <QByteArrayList>
#include <QString>
#include <QVersionNumber>

#include <functional>

class QQmlEngine;
class QRhiTexture;
class QVulkanInstance;

namespace PhosphorEngineRuntime {

/**
 * @brief What the overlays need from the host that presents them, beyond the
 * layer-shell transport.
 *
 * A host on KWin can present through Qt's Wayland platform plugin, pick the
 * graphics API and Vulkan instance at startup, and import its KWin effect's
 * dma-buf window thumbnails on the GPU. A host that renders the overlays into
 * its own scene answers with its own render backend and may import nothing.
 *
 * Given to OverlayService at construction (EngineRuntime::Platform::presentation)
 * and owned by it; it outlives the overlay QML engine, which the service
 * destroys first.
 *
 * ## Offscreen QQuickRenderControl host contracts
 *
 * When the host's ILayerShellTransport::providesWindows() returns true and
 * createWindow() supplies a QQuickWindow backed by a QQuickRenderControl:
 *
 * 1. **frameSwapped contract (priming and keyboard grab)**:
 *    OverlayService::primeSurfaceRenderPipeline() shows a freshly constructed
 *    shell once and waits for QQuickWindow::frameSwapped() before hiding it
 *    back to idle. ShellHost::syncSurfaceState() also defers promoting a
 *    newly remapped surface to KeyboardInteractivity::Exclusive (cheatsheet)
 *    until its first QQuickWindow::frameSwapped(). Qt's QQuickRenderControl
 *    does not emit frameSwapped() automatically after render(); an offscreen
 *    host must emit QQuickWindow::frameSwapped() (queued) after each presented
 *    sync()/render() pass on a mapped overlay window so both priming and
 *    exclusive keyboard promotion complete cleanly.
 *
 * 2. **Overlay input, focus, and grab expectations**:
 *    - *Zone overlay, scroll drop indicator, OSD*: click-through
 *      (Qt::WindowTransparentForInput set by ShellHost) and
 *      KeyboardInteractivity::None.
 *    - *Zone selector*: click-through (Qt::WindowTransparentForInput) and
 *      KeyboardInteractivity::None. Selection is driven from C++
 *      (updateSelectorPosition); ZoneSelectorContent declares no pointer or
 *      key handlers.
 *    - *Snap assist and layout picker*: pointer-modal
 *      (Qt::WindowTransparentForInput cleared while visible) and
 *      KeyboardInteractivity::None. The host hit-tests the overlay node and
 *      delivers pointer/wheel events into the offscreen QQuickWindow in window
 *      coordinates; keyboard navigation and Escape arrive through global
 *      shortcuts, not window focus.
 *    - *Shortcut cheatsheet*: pointer-modal (Qt::WindowTransparentForInput
 *      cleared while visible) and KeyboardInteractivity::Exclusive while
 *      visible. The host activates the offscreen QQuickWindow and routes key
 *      events into it so typing reaches the cheatsheet search field.
 *
 * 3. **Animation timing**: Overlay QML animations connect to
 *    QQuickWindow::beforeRendering (QtQuickClock) and advance through Qt's
 *    QAnimationDriver. An in-process compositor host installs its own
 *    QAnimationDriver driven by its frame scheduler and advances it in
 *    lockstep with QQuickRenderControl::polishItems()/sync()/render().
 *
 * 4. **Shader bake threading**: QShaderBaker / glslang bakes serialize on a
 *    single process-wide mutex inside PhosphorRendering::ShaderCompiler.
 *    EngineRuntime runs warm-up bakes on a single-threaded background pool
 *    and emits EngineRuntime::shaderWarmupCompleted() when the initial pass
 *    finishes. A compositor host must never invoke shader bakes on the thread
 *    that renders its output frames.
 */
class PHOSPHORENGINERUNTIME_EXPORT ISurfacePresentationHost
{
public:
    virtual ~ISurfacePresentationHost() = default;

    /// How the overlay windows render.
    struct RenderBackend
    {
        /// Where the graphics pipeline cache lives across runs. Empty: none.
        QString pipelineCachePath;
        /// The Vulkan instance the process already made. Null lets Qt make one
        /// when the graphics API is Vulkan.
        QVulkanInstance* vulkanInstance = nullptr;
        QVersionNumber vulkanApiVersion = QVersionNumber(1, 1);
        /// Extra device extensions the host's thumbnail import needs.
        QByteArrayList vulkanDeviceExtensions;
        /// Render every overlay window through one graphics device, so that
        /// each screen does not add a device of its own. Needs the basic
        /// render loop, which the host chooses before QGuiApplication exists
        /// (see PhosphorSurfaces::SurfaceManagerConfig::shareGraphicsDevice).
        bool shareGraphicsDevice = false;
    };
    virtual RenderBackend renderBackend() const = 0;

    /// The overlay QML engine exists: register the host's image providers on
    /// it. Called once per engine.
    virtual void configureQmlEngine(QQmlEngine& engine) = 0;

    /// Called with the image:// URL of an imported thumbnail once it can be
    /// shown.
    using RevealThumbnail = std::function<void(const QString& url)>;

    /// Whether the host knows yet if it can import a dma-buf thumbnail. The
    /// overlay service asks before each @ref importThumbnail. False answers
    /// the producer with DmabufThumbnailResult::NotReady, which is no verdict
    /// on its buffers, and the buffer is not imported. For example, a host
    /// that imports with the graphics device of its windows does not know
    /// that device until a window has rendered. Default: true.
    virtual bool thumbnailImportReady()
    {
        return true;
    }

    /// A window thumbnail arrived as a dma-buf. Returns whether the host took
    /// it: false makes the producer fall back to raw pixels. When it is taken,
    /// @p reveal runs, now or once the buffer is ready, with its URL.
    virtual bool importThumbnail(const QString& compositorHandle, const DmabufThumbnailDesc& desc,
                                 RevealThumbnail reveal) = 0;

    /// Optional in-process fast path: import a window thumbnail directly from a
    /// host-owned QRhiTexture without exporting a dma-buf. Returns true when
    /// taken and calls @p reveal with its image:// URL. Default returns false.
    virtual bool importThumbnailTexture(const QString& compositorHandle, QRhiTexture* texture, RevealThumbnail reveal)
    {
        Q_UNUSED(compositorHandle)
        Q_UNUSED(texture)
        Q_UNUSED(reveal)
        return false;
    }

    /// The URL of an already-revealed imported thumbnail for the window, or
    /// empty, for the warm cache snap assist reads when it opens.
    virtual QString thumbnailUrlFor(const QString& compositorHandle) const = 0;

    /// Snap assist's thumbnail cache went cold: drop the imported thumbnails.
    virtual void clearThumbnails() = 0;

    /// Called before SurfaceManager tears down a lost shared QRhi. Release GPU
    /// resources and cancel pending import work bound to the old device here.
    virtual void onSharedGraphicsDeviceAboutToReset()
    {
    }

    /// Called after SurfaceManager recreates the shared QRhi and attaches it to
    /// surviving windows. Refresh device-dependent import state here.
    virtual void onSharedGraphicsDeviceRecreated()
    {
    }

    /// Called when shared QRhi recovery exhausts its retry budget. Disable GPU
    /// import cleanly so later requests fall back.
    virtual void onSharedGraphicsDeviceRecoveryFailed()
    {
    }
};

} // namespace PhosphorEngineRuntime
