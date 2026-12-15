// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZoneRendering/ZoneShaderItem.h>
#include <PhosphorZoneRendering/ZoneEntryScaffold.h>
#include <PhosphorZoneRendering/ZoneShaderNodeRhi.h>

#include "zonerenderinglogging.h"

#include <PhosphorZones/ZoneDefaults.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <PhosphorRendering/ShaderEffect.h>
#include <PhosphorRendering/ZoneShaderCommon.h>
#include <PhosphorRendering/ZoneShaderNodeRhi.h>
#include <PhosphorRendering/ZoneUniformExtension.h>

#include <QImage>
#include <QMetaType>
#include <QMutexLocker>
#include <QVariantMap>

#include <mutex>

// Lock the assumption made in updatePaintNode() that the base
// ShaderEffect's syncBasePropertiesToNode covers all 4 user-texture
// slots. If the base library ever grows or shrinks its slot count
// without us updating the override's local sync logic, this trips
// the build instead of silently dropping (or double-pushing) slots.
static_assert(PhosphorRendering::kMaxUserTextureSlots == 4,
              "ZoneShaderItem assumes ShaderEffect base sync covers 4 user-texture slots");

namespace PhosphorZoneRendering {

// QVariantMap payload keys for zone snapshots passed from QML / overlay
// glue down to parseZoneData. Distinct from PhosphorZones::ZoneJsonKeys
// (which owns the ON-DISK wire-format keys) — these are runtime-only,
// renderer-internal payload keys, not part of the zone/layout file
// format.
//
// NOT a single source of truth, despite an earlier version of this comment
// saying so. These serve the READER (parseZoneData below) only. Two writers
// spell the same ten keys independently: the daemon's zoneToVariantMap, from
// its own anonymous-namespace copy in runtime/overlay/overlay_data.cpp, and
// the preview host's writeZoneAppearance in shaderpreview/shaderpreviewcontroller.cpp,
// which spells them inline. A typo in any one of the three still fails
// silently through the default-value fallback, so the three must be kept in
// step by hand until they are hoisted into one shared header.
namespace ZoneSnapshotKeys {
inline constexpr QLatin1String FillR{"fillR"};
inline constexpr QLatin1String FillG{"fillG"};
inline constexpr QLatin1String FillB{"fillB"};
inline constexpr QLatin1String FillA{"fillA"};
inline constexpr QLatin1String BorderR{"borderR"};
inline constexpr QLatin1String BorderG{"borderG"};
inline constexpr QLatin1String BorderB{"borderB"};
inline constexpr QLatin1String BorderA{"borderA"};
inline constexpr QLatin1String ShaderBorderRadius{"shaderBorderRadius"};
inline constexpr QLatin1String ShaderBorderWidth{"shaderBorderWidth"};
} // namespace ZoneSnapshotKeys

namespace {

// Pre-materialized UTF-16 QString keys for single-pass equality checks in
// parseZoneData(). Comparing UTF-16 keys directly avoids per-character Latin-1
// widening inside the per-zone iterator loop.
struct CachedZoneKeys
{
    QString x{QLatin1String(::PhosphorZones::ZoneJsonKeys::X)};
    QString y{QLatin1String(::PhosphorZones::ZoneJsonKeys::Y)};
    QString width{QLatin1String(::PhosphorZones::ZoneJsonKeys::Width)};
    QString height{QLatin1String(::PhosphorZones::ZoneJsonKeys::Height)};
    QString zoneNumber{QLatin1String(::PhosphorZones::ZoneJsonKeys::ZoneNumber)};
    QString isHighlighted{QLatin1String(::PhosphorZones::ZoneJsonKeys::IsHighlighted)};
    QString shaderBorderRadius{ZoneSnapshotKeys::ShaderBorderRadius};
    QString shaderBorderWidth{ZoneSnapshotKeys::ShaderBorderWidth};
    QString fillR{ZoneSnapshotKeys::FillR};
    QString fillG{ZoneSnapshotKeys::FillG};
    QString fillB{ZoneSnapshotKeys::FillB};
    QString fillA{ZoneSnapshotKeys::FillA};
    QString borderR{ZoneSnapshotKeys::BorderR};
    QString borderG{ZoneSnapshotKeys::BorderG};
    QString borderB{ZoneSnapshotKeys::BorderB};
    QString borderA{ZoneSnapshotKeys::BorderA};
};

const CachedZoneKeys& zoneKeys()
{
    static const CachedZoneKeys kKeys;
    return kKeys;
}

static_assert(QLatin1String(::PhosphorZones::ZoneJsonKeys::X).size() == 1);
static_assert(QLatin1String(::PhosphorZones::ZoneJsonKeys::Y).size() == 1);
static_assert(QLatin1String(::PhosphorZones::ZoneJsonKeys::Width).size() == 5);
static_assert(QLatin1String(::PhosphorZones::ZoneJsonKeys::Height).size() == 6);
static_assert(QLatin1String(::PhosphorZones::ZoneJsonKeys::ZoneNumber).size() == 10);
static_assert(QLatin1String(::PhosphorZones::ZoneJsonKeys::IsHighlighted).size() == 13);
static_assert(ZoneSnapshotKeys::FillR.size() == 5);
static_assert(ZoneSnapshotKeys::FillG.size() == 5);
static_assert(ZoneSnapshotKeys::FillB.size() == 5);
static_assert(ZoneSnapshotKeys::FillA.size() == 5);
static_assert(ZoneSnapshotKeys::BorderR.size() == 7);
static_assert(ZoneSnapshotKeys::BorderG.size() == 7);
static_assert(ZoneSnapshotKeys::BorderB.size() == 7);
static_assert(ZoneSnapshotKeys::BorderA.size() == 7);
static_assert(ZoneSnapshotKeys::ShaderBorderWidth.size() == 17);
static_assert(ZoneSnapshotKeys::ShaderBorderRadius.size() == 18);

} // namespace

// ============================================================================
// Construction / Destruction
// ============================================================================

ZoneShaderItem::ZoneShaderItem(QQuickItem* parent)
    : PhosphorRendering::ShaderEffect(parent)
    , m_zoneExtension(std::make_shared<PhosphorRendering::ZoneUniformExtension>())
{
    // Register the labels payload metatype + a QImage→ZoneLabelTexture converter
    // once per process. The daemon overlay path assigns a sparse payload
    // directly, but the settings shader preview still hands a full QImage
    // to the (now ZoneLabelTexture-typed) labelsTexture property; the converter
    // wraps such an image as a single full-size tile so those paths keep working
    // unchanged. Done here so any process that uses ZoneShaderItem gets it
    // without touching its main().
    static std::once_flag labelTypeOnce;
    std::call_once(labelTypeOnce, [] {
        qRegisterMetaType<PhosphorRendering::ZoneLabelTexture>();
        QMetaType::registerConverter<QImage, PhosphorRendering::ZoneLabelTexture>(
            &PhosphorRendering::ZoneLabelTexture::fromImage);
    });

    // Install our ZoneUniformExtension on the base class. We call the
    // qualified base setter to bypass our own setUniformExtension() override
    // (which rejects caller-supplied extensions). Thereafter, every
    // updatePaintNode() → syncBasePropertiesToNode() pushes this extension
    // down to the render node, so the zone UBO region stays populated across
    // scene-graph node recreations.
    ShaderEffect::setUniformExtension(m_zoneExtension);

    // Shader include paths, so #include <common.glsl> in zone.vert/effect.frag
    // resolves against every trusted overlay root rather than stopping at the
    // user one (which has user shaders but NOT common.glsl). Shared with the
    // daemon warm bake: both must compile against the same list or their
    // bake-cache keys diverge.
    const QStringList includePaths = expandShaderIncludePaths();
    setShaderIncludePaths(includePaths);

    // Zone default colors (the shader effect's own defaults are all
    // transparent). PhosphorZones' defaults are the ones the engine's settings
    // fall back to as well.
    setCustomColor1(::PhosphorZones::ZoneDefaults::HighlightColor);
    setCustomColor2(::PhosphorZones::ZoneDefaults::InactiveColor);
    setCustomColor3(::PhosphorZones::ZoneDefaults::BorderColor);
}

ZoneShaderItem::~ZoneShaderItem()
{
    // Nothing to do HERE: updatePaintNode registers its node with the base
    // (registerRenderNode), so the base ~ShaderEffect severs the node's
    // back-pointer (invalidateItem) and the sceneGraphAboutToStop handler
    // releases its GPU resources — same coverage as SurfaceShaderItem. The
    // scene graph owns and deletes the node itself; the zero-size branch in
    // updatePaintNode handles the live resize-to-zero case.
}

// ============================================================================
// Render Node Factory
// ============================================================================

PhosphorRendering::ShaderNodeRhi* ZoneShaderItem::createShaderNode()
{
    return new PhosphorRendering::ZoneShaderNodeRhi(this);
}

// ============================================================================
// Refuse external uniform-extension replacement
// ============================================================================

void ZoneShaderItem::setUniformExtension(std::shared_ptr<PhosphorShaders::IUniformExtension> extension)
{
    // The zone UBO layout is load-bearing: this item's own constructor installs
    // a ZoneUniformExtension whose byte layout matches common.glsl's zone
    // arrays. Accepting a caller-supplied extension here would either
    // de-align that layout or silently replace zone rendering with garbage.
    // Log loudly at the point of misuse instead of inheriting the base
    // class's silent-store behavior.
    Q_UNUSED(extension);
    qCWarning(lcZoneRendering) << "ZoneShaderItem::setUniformExtension: ignored: zone rendering owns its own"
                               << "IUniformExtension (ZoneUniformExtension) and cannot accept a replacement.";
}

// ============================================================================
// Zone Data Parsing
// ============================================================================

void ZoneShaderItem::parseZoneData()
{
    // Get current resolution for normalization
    const float resW = iResolution().width() > 0 ? static_cast<float>(iResolution().width()) : 1.0f;
    const float resH = iResolution().height() > 0 ? static_cast<float>(iResolution().height()) : 1.0f;
    const float invResW = 1.0f / resW;
    const float invResH = 1.0f / resH;

    const CachedZoneKeys& keys = zoneKeys();
    const qsizetype zoneCount = m_zones.size();
    const float defaultBorderRadius = static_cast<float>(::PhosphorZones::ZoneDefaults::BorderRadius);
    const float defaultBorderWidth = static_cast<float>(::PhosphorZones::ZoneDefaults::BorderWidth);

    // Reuse scratch buffers (capacity stays warm across frames when unshared).
    m_parseRects.resize(zoneCount);
    m_parseFillColors.resize(zoneCount);
    m_parseBorderColors.resize(zoneCount);
    m_baseHighlights.resize(static_cast<size_t>(zoneCount));

    int highlightedCount = 0;

    for (qsizetype index = 0; index < zoneCount; ++index) {
        const QVariant& zoneVar = m_zones.at(index);
        QVariantMap fallbackMap;
        const QVariantMap* zPtr = nullptr;
        if (zoneVar.metaType().id() == QMetaType::QVariantMap) {
            zPtr = static_cast<const QVariantMap*>(zoneVar.constData());
        } else {
            fallbackMap = zoneVar.toMap();
            zPtr = &fallbackMap;
        }
        const QVariantMap& z = *zPtr;

        float px = 0.0f;
        float py = 0.0f;
        float pw = 0.0f;
        float ph = 0.0f;
        int zoneNumber = 0;
        bool baseHighlighted = false;
        float borderRadius = defaultBorderRadius;
        float borderWidth = defaultBorderWidth;
        PhosphorRendering::ZoneColor fillColor{0.0f, 0.0f, 0.0f, 0.0f};
        PhosphorRendering::ZoneColor borderColor{1.0f, 1.0f, 1.0f, 1.0f};

        // Single pass over the QVariantMap avoids 16 separate red-black tree
        // searches per zone while validating exact key equality.
        for (auto it = z.constBegin(); it != z.constEnd(); ++it) {
            const QString& key = it.key();
            switch (key.size()) {
            case 1:
                if (key == keys.x) {
                    px = it.value().toFloat();
                } else if (key == keys.y) {
                    py = it.value().toFloat();
                }
                break;
            case 5:
                if (key == keys.width) {
                    pw = it.value().toFloat();
                } else if (key == keys.fillR) {
                    fillColor.r = it.value().toFloat();
                } else if (key == keys.fillG) {
                    fillColor.g = it.value().toFloat();
                } else if (key == keys.fillB) {
                    fillColor.b = it.value().toFloat();
                } else if (key == keys.fillA) {
                    fillColor.a = it.value().toFloat();
                }
                break;
            case 6:
                if (key == keys.height) {
                    ph = it.value().toFloat();
                }
                break;
            case 7:
                if (key == keys.borderR) {
                    borderColor.r = it.value().toFloat();
                } else if (key == keys.borderG) {
                    borderColor.g = it.value().toFloat();
                } else if (key == keys.borderB) {
                    borderColor.b = it.value().toFloat();
                } else if (key == keys.borderA) {
                    borderColor.a = it.value().toFloat();
                }
                break;
            case 10:
                if (key == keys.zoneNumber) {
                    zoneNumber = it.value().toInt();
                }
                break;
            case 13:
                if (key == keys.isHighlighted) {
                    baseHighlighted = it.value().toBool();
                }
                break;
            case 17:
                if (key == keys.shaderBorderWidth) {
                    borderWidth = it.value().toFloat();
                }
                break;
            case 18:
                if (key == keys.shaderBorderRadius) {
                    borderRadius = it.value().toFloat();
                }
                break;
            default:
                break;
            }
        }

        PhosphorRendering::ZoneRect& rect = m_parseRects[index];
        rect.x = px * invResW;
        rect.y = py * invResH;
        rect.width = pw * invResW;
        rect.height = ph * invResH;
        rect.zoneNumber = zoneNumber;
        m_baseHighlights[static_cast<size_t>(index)] = baseHighlighted ? 1u : 0u;
        rect.highlighted = baseHighlighted || (m_hoveredZoneIndex >= 0 && index == m_hoveredZoneIndex);
        rect.borderRadius = borderRadius;
        rect.borderWidth = borderWidth;

        if (rect.highlighted) {
            ++highlightedCount;
        }

        m_parseFillColors[index] = fillColor;
        m_parseBorderColors[index] = borderColor;
    }

    // Update zone counts. parseZoneData is a pure recompute helper; emitting
    // the zoneCount / highlightedCount NOTIFY signals is the CALLER's job.
    // setZones() captures the old counts and emits on change (setters.cpp);
    // the geometryChange and componentComplete callers deliberately do not,
    // because a resolution re-parse leaves the count invariant and the initial
    // parse predates any binding observer. Emitting here would double-fire.
    m_zoneCount = static_cast<int>(zoneCount);
    m_highlightedCount = highlightedCount;

    // Swap the snapshot buffers under the lock. The previous snapshot's buffers
    // return to m_parse* for reuse on the next parse.
    {
        QMutexLocker lock(&m_zoneDataMutex);
        m_zoneData.rects.swap(m_parseRects);
        m_zoneData.fillColors.swap(m_parseFillColors);
        m_zoneData.borderColors.swap(m_parseBorderColors);
        m_zoneData.zoneCount = m_zoneCount;
        m_zoneData.highlightedCount = m_highlightedCount;
        m_zoneData.version = ++m_dataVersion;
    }

    m_zoneDataDirty = true;
}

void ZoneShaderItem::updateHoveredHighlightOnly()
{
    int highlightedCount = 0;
    {
        QMutexLocker lock(&m_zoneDataMutex);
        const qsizetype expectedCount = m_zones.size();
        // Precondition: parseZoneData() populates m_zoneData and m_baseHighlights.
        if (m_zoneData.rects.size() != expectedCount || m_baseHighlights.size() != static_cast<size_t>(expectedCount)) {
            qCWarning(lcZoneRendering) << "updateHoveredHighlightOnly: zone data out of sync (rects="
                                       << m_zoneData.rects.size() << "baseHighlights=" << m_baseHighlights.size()
                                       << "zones=" << expectedCount << "). Call setZones first.";
            return;
        }
        const int count = static_cast<int>(expectedCount);
        for (int i = 0; i < count; ++i) {
            const bool highlighted = (m_baseHighlights[static_cast<size_t>(i)] != 0u)
                || (m_hoveredZoneIndex >= 0 && i == m_hoveredZoneIndex);
            m_zoneData.rects[i].highlighted = highlighted;
            if (highlighted) {
                ++highlightedCount;
            }
        }
        m_zoneData.highlightedCount = highlightedCount;
        m_zoneData.version = ++m_dataVersion;
    }
    const int oldCount = m_highlightedCount;
    m_highlightedCount = highlightedCount;
    if (oldCount != m_highlightedCount) {
        Q_EMIT highlightedCountChanged();
    }
    m_zoneDataDirty = true;
}

// ============================================================================
// Thread-Safe Zone Data Accessors
// ============================================================================

PhosphorRendering::ZoneDataSnapshot ZoneShaderItem::getZoneDataSnapshot() const
{
    QMutexLocker lock(&m_zoneDataMutex);
    return m_zoneData;
}

// ============================================================================
// Scene Graph Integration
// ============================================================================

QSGNode* ZoneShaderItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data)
{
    Q_UNUSED(data)

    if (width() <= 0 || height() <= 0) {
        if (oldNode) {
            // Mirror the parent ShaderEffect's zero-size branch: sever the
            // node's back-pointer to this item via invalidateItem() before
            // deleting it, so any in-flight render-thread access fails safe
            // instead of walking a freed item.
            static_cast<PhosphorRendering::ZoneShaderNodeRhi*>(oldNode)->invalidateItem();
            // Deregister from the base so its destructor doesn't invalidate
            // a dangling pointer.
            registerRenderNode(nullptr);
            delete oldNode;
        }
        return nullptr;
    }

    // freshNode covers SG-deletion + first-call: a brand-new node has no shader
    // baked, so it must trigger a load even when nothing is dirty.
    bool freshNode = false;
    auto* node = static_cast<PhosphorRendering::ZoneShaderNodeRhi*>(oldNode);
    if (!node) {
        // Scene graph deleted the previous node, or first call. Route node
        // creation through the parent's createShaderNode() factory hook so
        // both ShaderEffect subclasses (this and tools/shader-render's
        // RenderEffect) follow the same factory pattern — and a future
        // refactor to delegate updatePaintNode to the parent picks up the
        // right node type for free.
        node = static_cast<PhosphorRendering::ZoneShaderNodeRhi*>(createShaderNode());
        freshNode = true;
        qCDebug(lcZoneRendering) << "updatePaintNode: created NEW ZoneShaderNodeRhi (oldNode was null)";
    }
    // REGISTER the node with the base, on every frame rather than only the
    // fresh-node path: this override replaces the base updatePaintNode that
    // normally does the tracking, so without it the base destructor /
    // sceneGraphAboutToStop teardown silently no-ops for this item. The scene
    // graph can also swap in a node the base is not tracking, and a reuse-path
    // frame is the only chance to notice.
    registerRenderNode(node);
    // No per-frame log on the reuse path: updatePaintNode runs on every rendered
    // frame, so logging here floods the journal at the repaint rate.

    // ── Sync base properties (time, params, colors, audio, multipass, depth, wallpaper) ──
    // syncBasePropertiesToNode now also pushes m_uniformExtension down to the
    // node — we seeded it in our constructor (qualified base setter to bypass
    // our own override) with our internal ZoneUniformExtension, so the zone
    // UBO region stays populated across scene-graph node recreations without
    // any extra plumbing here.
    // syncBasePropertiesToNode pushes user textures (slots 0..3) already.
    syncBasePropertiesToNode(node);

    // The sourceItem texture provider, which syncBasePropertiesToNode deliberately does NOT
    // push: its docblock makes it the duty of any subclass replacing updatePaintNode, and the
    // surface twin does the same. No in-tree host calls setSourceItem on a zone item, so this
    // is the base contract met rather than a live binding. Pushed every paint so a late
    // setSourceItem is picked up and a torn-down source (QPointer auto-nulls) clears it.
    if (QQuickItem* src = sourceItem(); src && src->isTextureProvider()) {
        node->setSourceTextureProvider(src->textureProvider());
    } else {
        node->setSourceTextureProvider(nullptr);
    }

    // ── Sync labels texture (zone-specific, not in parent) ───────────
    {
        QMutexLocker lock(&m_labelsTextureMutex);
        node->setLabelsTexture(m_labelsTexture);
    }

    // ── Sync shader source ───────────────────────────────────────────
    // Reload only on an actual dirty flag (runtime setShaderSource /
    // setShaderIncludePaths / reloadShader, or device-loss via
    // sceneGraphAboutToStop) or a freshly created node. This mirrors
    // ShaderEffect::updatePaintNode and its warning: do NOT reload on
    // !node->isShaderReady() — a permanent load/compile failure leaves the node
    // un-ready forever, so reloading on it re-runs the loader + glslang bake on
    // EVERY frame (hard CPU spike + journal flood). A transient failure retries
    // on the next genuine shaderSource/param change, which sets the dirty flag.
    const bool wasDirty = consumeShaderDirty();
    const bool needLoad = wasDirty || freshNode;
    const bool shaderSourceValid = shaderSource().isValid() && !shaderSource().isEmpty();
    // Set only by a SUCCESSFUL load in this sync, and read by the status block at the
    // bottom. Same reason as the SurfaceShaderItem twin: this override replaces
    // ShaderEffect::updatePaintNode rather than delegating, so the base's latch does not
    // cover it. Without it a load that just succeeded gets the PREVIOUS shader's resident
    // bake error stamped over its Ready, because invalidateShader() only raises the dirty
    // flag and the node clears its error inside prepare()'s bake, which has not run yet.
    bool loadSucceededThisSync = false;

    if (needLoad) {
        if (shaderSourceValid) {
            // The base's resolver, not a local copy. Both overrides had hand-rolled one that
            // dropped its `url.path()` fallback, so a scheme-less URL (which setShaderSource
            // accepts) resolved to nothing, and the vertex arm below then reported it as a
            // missing zone.vert rather than as the fragment-path failure it was. The base's
            // form is also stricter now (it rejects a non-local scheme and a relative path),
            // which is why a subclass must not roll its own.
            const QString fragPath = localShaderPath(shaderSource());

            // Resolve vertex shader: per-shader zone.vert > zone.vert from the
            // include paths. Shared with the daemon warm bake via
            // resolveZoneVertexPath so the two cannot pick different files —
            // the resolved path is part of the bake-cache key.
            const QString vertPath = resolveZoneVertexPath(fragPath, shaderIncludePaths());

            node->setShaderIncludePaths(shaderIncludePaths());
            // T1.4: install the zone entry-point scaffold so a pack authored as
            // just `vec4 pZone(ZoneCtx)` / `pImage(vec2)` (no main()) is
            // assembled — prologue prepended, generated main() appended — before
            // include expansion. A traditional pack with its own main() is left
            // untouched. Must match the warm-bake scaffold (daemon.cpp) so the
            // bake-cache key agrees.
            node->setEntryScaffold(zoneEntryPrologue(), zoneEntryCandidates());
            // T1.1 (zone): push the generated `#define p_<id> ...` preamble
            // (set on this item via the paramPreamble Q_PROPERTY by the overlay)
            // so loadFragmentShader splices it and keys the bake cache on it.
            // Empty when the pack declares no params, or for a pack not yet
            // migrated to p_ names — a no-op either way.
            node->setParamPreamble(paramPreamble());
            qCDebug(lcZoneRendering) << "Shader include paths:" << shaderIncludePaths() << "vertPath:" << vertPath;

            node->setVertexShaderSource(QString());
            node->setFragmentShaderSource(QString());

            bool loaded = true;
            // Tested BEFORE the vertex arms, which would otherwise blame a missing zone.vert
            // for a fragment-path problem: the zone.vert lookup is keyed on fragPath's own
            // directory, so an empty fragPath makes it fail too and "No vertex shader found
            // for ''" is what the journal would carry.
            // Set by the two arms that do NOT come from a node call, because those leave the
            // node's resident shaderError untouched: setVertex/FragmentShaderSource clear the
            // path and mtime but not the error. The node clears it only inside prepare()'s bake
            // and in clearBakedShader, neither of which has run when the else branch reads it.
            // Without this, a reload whose URL resolves to nothing reported the PREVIOUS
            // shader's compile error as its reason.
            QString failureReason;
            if (fragPath.isEmpty()) {
                qCWarning(lcZoneRendering) << "Shader URL resolved to no usable path:" << shaderSource();
                failureReason = QStringLiteral("Shader URL resolved to no usable path: ") + shaderSource().toString();
                loaded = false;
            }
            if (loaded && !vertPath.isEmpty()) {
                if (!node->loadVertexShader(vertPath)) {
                    qCWarning(lcZoneRendering)
                        << "Failed to load vertex shader:" << vertPath << "error:" << node->shaderError();
                    loaded = false;
                }
            } else if (loaded) {
                qCWarning(lcZoneRendering) << "No vertex shader found for" << fragPath
                                           << "(expected zone.vert in the shader dir or a search path)";
                // Carries the journal line's parenthetical BYTE FOR BYTE, so a user comparing the
                // on-screen text against the journal reads one sentence rather than two. The text
                // is what matters here: it reaches the live overlay's own inline card
                // (RenderNodeOverlayContent) and the settings browser's ShaderErrorBanner.
                failureReason = QStringLiteral("No vertex shader found for ") + fragPath
                    + QStringLiteral(" (expected zone.vert in the shader dir or a search path)");
                loaded = false;
            }

            // Load fragment shader. The failure is LOGGED here: neither loadFragmentShader nor
            // setError writes a journal line, so the commonest failure of all (a pack's own
            // GLSL, or an include it cannot resolve) was silent from the daemon overlay path,
            // which reads no stage status. Both vertex arms above already warn.
            if (loaded) {
                if (!node->loadFragmentShader(fragPath)) {
                    qCWarning(lcZoneRendering)
                        << "Failed to load fragment shader:" << fragPath << "error:" << node->shaderError();
                    loaded = false;
                }
            }

            if (loaded) {
                // The BUFFER passes too. Their sources are re-armed only by
                // setBufferShaderPaths, which returns early when the path list is
                // unchanged, and an in-place edit of a pass's source leaves it
                // unchanged. In the SUCCESS branch, so a failed reload does not
                // discard buffer bakes it cannot replace. The re-read itself stays
                // lazy, in prepare()'s bakeBufferShaders.
                // Same reason as the SurfaceShaderItem twin: this override replaces
                // ShaderEffect::updatePaintNode rather than delegating to it, and the
                // zone reload path (settings.cpp -> PassiveOverlayShell.qml ->
                // ZoneShaderRenderer.qml) lands here.
                node->invalidateBufferShaders();
                node->invalidateShader(); // Ensure node re-bakes
                setStatus(Status::Ready);
                loadSucceededThisSync = true;
                // Force zone data resync when shader changes successfully
                m_zoneDataDirty = true;
                // One extra frame so prepare()'s bake can report its real outcome, as the base
                // does. A successful LOAD is not a successful BAKE. This item never ticks on
                // its own (playing stays false) and both hosts push iTime instead, each push
                // calling update() — so what this closes is the narrow case of a load landing
                // on the last tick before the shader timer stops or the window hides, where a
                // compile failure would stand as Ready and ZoneShaderRenderer's shaderError
                // would never fire for it.
                update();
            } else {
                // An arm that set its OWN reason wins: the node's error belongs to whatever was
                // baked last, which on those two arms is the PREVIOUS shader. Otherwise read
                // the node's error BEFORE clearing, since clearBakedShader wipes it along with
                // the resident bake.
                QString errorMsg = failureReason;
                if (errorMsg.isEmpty()) {
                    errorMsg = node->shaderError();
                }
                if (errorMsg.isEmpty()) {
                    errorMsg = QStringLiteral("Shader loading failed because a required file is missing");
                }
                // Drop the partially-set sources and the resident bake
                // together (same pattern as ShaderEffect::updatePaintNode):
                // on the node-REUSE path a previously good bake keeps
                // isShaderReady() true, and the status block below would
                // promote the Error back to Ready in the same sync; the
                // armed rebake would then stamp an "empty source" error
                // over this real one on the next prepare().
                node->setVertexShaderSource(QString());
                node->setFragmentShaderSource(QString());
                node->clearBakedShader();
                setError(errorMsg);
            }
        } else {
            // Source empty — clear node. clearBakedShader (not
            // invalidateShader) drops the resident bake so the status block
            // below cannot promote Null back to Ready, and cancels the
            // rebake so a deliberate clear does not end at a manufactured
            // "empty source" Error.
            node->setVertexShaderSource(QString());
            node->setFragmentShaderSource(QString());
            node->clearBakedShader();
            setStatus(Status::Null);
        }
    }

    // ── Logical-to-device scale for the lengths in zoneParams ────────
    //
    // Corner radius and border width arrive from settings in LOGICAL px, while
    // the shader's rect / fragCoord space follows iResolution. Ask the base for
    // the exact factor it scaled iResolution by, so the two cannot disagree.
    //
    // This used to re-derive the ratio here, duplicating the base's logic
    // across a library boundary and reading a different member that only
    // aliases the base's because the constructor installs one into the other.
    // Any later change to how the base derives it would have left zoneScale
    // silently disagreeing with iResolution, which is the one invariant this
    // call exists to hold.
    //
    // Pushed unconditionally rather than under m_zoneDataDirty: moving the
    // overlay to a differently-scaled screen changes the ratio without
    // touching zone contents, and setScale() early-outs when the value is
    // unchanged, so the steady-state cost is a mutex lock and a compare.
    // setScale is [[nodiscard]] and its contract says the caller reports a
    // rejection, so this branch handles it. No current DPR source can trigger
    // it: effectiveResolutionScale() returns either the window's device-pixel
    // ratio or literal 1.0, both always positive and finite. It is a backstop
    // against that contract changing, not an observed runtime state.
    const qreal scale = effectiveResolutionScale();
    if (!m_zoneExtension->setScale(static_cast<float>(scale)) && !m_loggedBadScale) {
        m_loggedBadScale = true;
        qCWarning(lcZoneRendering)
            << "ZoneShaderItem: rejected out-of-contract zone scale" << scale
            << "- keeping the last good value. Corner radii and border widths will not track this screen.";
    }

    // ── Sync zone data to the node AFTER shader is ready ─────────────
    //
    // Three things happen together:
    //   1. Convert our thread-safe ZoneDataSnapshot into the wire-format
    //      ZoneData vector the extension's writer expects.
    //   2. Push zone contents into m_zoneExtension (writes the UBO region).
    //   3. Tell the node the new counts so it can update appField0/appField1
    //      for the shader's per-zone loops / highlight gating.
    //
    // The extension update bypasses the node entirely — the node is a
    // transient scene-graph object that gets recreated on releaseResources,
    // while the extension lives for the lifetime of this item.
    if (m_zoneDataDirty.load()) {
        if (node->isShaderReady()) {
            m_zoneDataDirty.store(false);
            PhosphorRendering::ZoneDataSnapshot snapshot = getZoneDataSnapshot();

            // The UBO's zone arrays are fixed at MaxZones, and both the
            // extension writer and setZoneCounts clamp to it, so an oversized
            // layout truncates rather than corrupting. Truncation is silent
            // everywhere else in the chain though, and the symptom is zones
            // that simply do not appear, so say so once.
            if (snapshot.zoneCount > PhosphorRendering::MaxZones && !m_loggedZoneOverflow) {
                m_loggedZoneOverflow = true;
                qCWarning(lcZoneRendering)
                    << "ZoneShaderItem: layout has" << snapshot.zoneCount << "zones but the shader UBO holds"
                    << PhosphorRendering::MaxZones << "- the excess will not be rendered.";
            }

            // Clamped: everything past MaxZones is discarded by
            // updateFromZones() anyway, so building it (two QColor conversions
            // apiece) is pure waste on an oversized layout. The raw count still
            // goes to setZoneCounts and to the warning above, both of which
            // want the true number.
            const int syncCount = qMin(snapshot.zoneCount, PhosphorRendering::MaxZones);
            m_syncZoneDataScratch.resize(syncCount);

            int uploadedHighlighted = 0;
            for (int i = 0; i < syncCount; ++i) {
                PhosphorRendering::ZoneData& zd = m_syncZoneDataScratch[i];

                // Rectangle (already normalized 0-1)
                const PhosphorRendering::ZoneRect& rect = snapshot.rects[i];
                zd.rect = QRectF(static_cast<qreal>(rect.x), static_cast<qreal>(rect.y), static_cast<qreal>(rect.width),
                                 static_cast<qreal>(rect.height));
                zd.zoneNumber = rect.zoneNumber;
                zd.isHighlighted = rect.highlighted;
                zd.borderRadius = rect.borderRadius;
                zd.borderWidth = rect.borderWidth;

                // Fill color
                const PhosphorRendering::ZoneColor& fill = snapshot.fillColors[i];
                zd.fillColor = QColor::fromRgbF(static_cast<float>(fill.r), static_cast<float>(fill.g),
                                                static_cast<float>(fill.b), static_cast<float>(fill.a));

                // Border color
                const PhosphorRendering::ZoneColor& border = snapshot.borderColors[i];
                zd.borderColor = QColor::fromRgbF(static_cast<float>(border.r), static_cast<float>(border.g),
                                                  static_cast<float>(border.b), static_cast<float>(border.a));

                if (rect.highlighted) {
                    ++uploadedHighlighted;
                }
            }

            m_zoneExtension->updateFromZones(m_syncZoneDataScratch);
            // Highlight count is the count AMONG THE UPLOADED zones, not among
            // all of them: on an oversized layout the shader can only see the
            // first MaxZones, so a snapshot-wide count would make appField1
            // claim more highlights than the shader has zones for.
            node->setZoneCounts(snapshot.zoneCount, uploadedHighlighted);
        }
        // If shader not ready, leave dirty flag set so we sync on next frame
    }

    // ── Update status based on shader node state ─────────────────────
    // One snapshot, as the base takes: two status() calls could straddle a write in principle,
    // and reading it once is the shape the base documents.
    const Status currentStatus = status();
    if (node->isShaderReady() && currentStatus != Status::Ready) {
        setStatus(Status::Ready);
    } else if (!loadSucceededThisSync && !node->shaderError().isEmpty() && currentStatus != Status::Error) {
        setError(node->shaderError());
    }

    // Mark node as dirty to trigger re-render
    node->markDirty(QSGNode::DirtyMaterial);

    return node;
}

// ============================================================================
// Geometry Handling
// ============================================================================

void ZoneShaderItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    // Let parent handle iResolution update
    PhosphorRendering::ShaderEffect::geometryChange(newGeometry, oldGeometry);

    // Re-parse zones with new resolution for normalization
    if (newGeometry.size() != oldGeometry.size() && !m_zones.isEmpty()) {
        parseZoneData();
    }
}

void ZoneShaderItem::componentComplete()
{
    PhosphorRendering::ShaderEffect::componentComplete();

    // Parse initial zone data if any
    if (!m_zones.isEmpty()) {
        parseZoneData();
    }
}

} // namespace PhosphorZoneRendering
