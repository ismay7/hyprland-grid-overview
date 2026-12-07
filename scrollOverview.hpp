#pragma once

#define WLR_USE_UNSTABLE

#include "globals.hpp"
#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprland/src/helpers/AnimatedVariable.hpp>
#include <hyprland/src/helpers/signal/Signal.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/helpers/time/Time.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <functional>
#include <hyprland/src/render/Framebuffer.hpp>
#include <hyprland/src/render/types.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <xkbcommon/xkbcommon.h>

#include "Config.hpp"
#include "DropIndicator.hpp"
#include "IOverview.hpp"

class CMonitor;
struct wl_event_source;

class CScrollOverview : public IOverview {
  public:
    CScrollOverview(PHLWORKSPACE startedOn_, bool swipe = false, PHLMONITOR monitor = {});
    ~CScrollOverview() override;

    void         render() override;
    void         damage() override;
    void         requestInputFrame() override;
    void         markBlurDirty();
    void         markBackdropBlurDirty();
    void         onDamageReported() override;
    bool         shouldHandleSurfaceDamage(SP<CWLSurfaceResource> surface) override;
    bool         shouldAllowSurfaceFrame(SP<CWLSurfaceResource> surface, const Time::steady_tp& now) override;
    bool         shouldAllowRealtimePreviewSchedule() override;
    bool         shouldSuppressRenderDamage() const override;
    void         onPreRender() override;
    std::string  specialTrayLayoutJson() const; // hl.plugin.gridoverview.tray_layout()
    void         cancelSpecialTrayRename(); // dismiss the centred rename field

    void         setClosing(bool closing) override;

    void         resetSwipe() override;
    void         onSwipeUpdate(double delta) override;
    void         onSwipeEnd() override;

    // close without a selection
    void         close() override;
    void         dismissTransient() override;
    bool         isClosing() const override;
    void         reopen() override;
    void         selectHoveredWorkspace() override;
    // grid mode: "fit" (whole grid), "center" (selected workspace centred) or "togglefit"; also affects the next opening
    static void  setGridViewMode(const std::string& mode);
    // one wheel notch of the continuous zoom: +1 zooms out (towards the whole grid), -1 zooms in (towards the desktop)
    void         zoomStep(float direction); // in wheel notches; fractions come from the trackpad
    // A trackpad gesture opens to the last grid zoom; SUPER + CTRL zoom instead starts at the desktop (zoom level 0).
    void         beginGestureOpen();
    bool         moveSelection(const std::string& direction) override;
    bool         windowDispatcherAction(const std::string& action) override;

    void         fullRender() override;
    bool         adoptNativeWindowDrag(PHLWINDOW expectedWindow = {});

  private:
    enum class ECloseMode {
        COMMIT_SELECTION,
        PRESERVE_MONITOR_STATE,
    };

    struct SWindowDragSnapshot {
        PHLWINDOW    window;
        PHLWORKSPACE workspace;
        CBox         box;
        CBox         visualBox;
        Vector2D     floatSize;
        Vector2D     tapeTranslation;
        Vector2D     grabOffsetLocal;
        Vector2D     grabRatio = Vector2D{0.5, 0.5};
        bool         startedTiled = false;
    };

    void       close(ECloseMode mode);
    void   rebuildWorkspaceImages();
    void   seedRememberedSelections();
    void   redrawAll(bool forcelowres = false);
    void   onWorkspaceChange();
    void   renderGlobalWallpaper(Render::CRenderContext& ctx, PHLMONITOR monitor, const Time::steady_tp& now);
    void   renderWallpaperLayers(PHLMONITOR monitor, const CBox& workspaceBox, float renderScale, const Time::steady_tp& now, float alpha = 1.F);
    void   renderWidgetLayers(PHLMONITOR monitor, const CBox& workspaceBox, float renderScale, const Time::steady_tp& now, float alpha = 1.F);
    void   updateBackdropBlurCache(PHLMONITOR monitor, int wallpaperMode, const Time::steady_tp& now);
    void   renderBackdropBlurCache(PHLMONITOR monitor);
    void   renderWorkspaceBackground(PHLMONITOR monitor, size_t workspaceIdx, size_t activeIdx, float workspacePitch, float renderScale, int wallpaperMode, const Time::steady_tp& now);
    void   renderSelectedHighlight(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale, int wallpaperMode, const Time::steady_tp& now);
    void   renderSelectedEmptyMarker(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale);
    void   renderWindowIcons(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale);
    // hover/focus chrome under the app icon (or centred where the icon would be): 2×3 grid
    // row1 layout: float / maximize / fullscreen — row2 specials: group / pin / close
    enum class EWindowChromeAction : uint8_t { Float, Maximize, Fullscreen, Group, Pin, Close };
    struct SWindowChromeButton {
        EWindowChromeAction action = EWindowChromeAction::Close;
        CBox                box;
        bool                active = false; // current window state (floating / maximized / …)
    };
    // icon/chrome autohide: hide as soon as another window clips the icon plate, plus hover override
    CBox                   windowOverviewIconPlateBox(const PHLWINDOW& window) const;
    bool                   windowIsTopmostAtIconAnchor(const PHLWINDOW& window) const;
    bool                   windowShowsOverviewIcon(const PHLWINDOW& window) const;
    bool                   windowShowsActionChrome(const PHLWINDOW& window) const;
    void                   updateHoveredChromeWindow();
    CBox                   windowActionChromeHostBox(const PHLWINDOW& window) const; // workspace-card box or pin-rail slot
    std::vector<SWindowChromeButton> windowActionChromeButtons(const PHLWINDOW& window, const CBox& windowBox, PHLMONITOR monitor) const;
    void                   renderWindowActionChrome(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale);
    // icons + chrome for pin-rail minis — must run after renderPinnedFloatingWindows
    void                   renderPinnedWindowOverlays(PHLMONITOR monitor, float renderScale);
    void                   drawWindowActionChromeButtons(const PHLWINDOW& window, const CBox& windowBox, PHLMONITOR monitor, float alpha, const CHyprColor& chrome);
    std::optional<std::pair<PHLWINDOW, EWindowChromeAction>> windowChromeActionAt(const Vector2D& pointLocal) const;
    void                   applyWindowChromeAction(const PHLWINDOW& window, EWindowChromeAction action);
    void                   ensureOverviewFloatSize(const PHLWINDOW& window); // default / remembered size after float
    float                  pinnedFloatingAnimationProgress() const;
    // pin rail: compact app-icon stack on the left edge of the focused workspace card
    std::vector<PHLWINDOW> pinnedRailWindows(PHLMONITOR monitor) const;
    CBox                   pinnedRailHostCard() const;
    CBox                   pinnedRailSlotBox(const PHLWINDOW& window, float* contentRenderScale = nullptr) const;
    CBox                   pinnedRailWindowBox(const PHLWINDOW& window, float* contentRenderScale = nullptr) const; // icon plate, lerped while opening
    // overview-local morph when pinning/unpinning (card ↔ rail), like open/close
    // Lifecycle: Idle (no pinMorph) → PendingTarget → Animating → Idle via endPinMorph()
    enum class EPinMorphPhase { PendingTarget, Animating };
    struct SPinMorph {
        PHLWINDOWREF   window;
        CBox           from;
        CBox           to;
        bool           pinning = true; // true: card→rail, false: rail→card
        EPinMorphPhase phase   = EPinMorphPhase::PendingTarget;
    };
    void                   beginPinMorph(const PHLWINDOW& window, const CBox& from, bool pinning);
    void                   endPinMorph(); // sole cleanup path (onEnd, tick, close, drag)
    void                   retargetPinMorphIfNeeded();
    void                   tickPinMorph(); // retarget + finish if animation done
    void                   snapshotPinMorphSources();
    void                   maybeAutoBeginPinMorphFromSnapshot();
    bool                   isPinMorphWindow(const PHLWINDOW& window) const;
    bool                   isPinMorphAnimating() const;
    CBox                   pinMorphBox(float* contentRenderScale = nullptr) const;
    float                  pinMorphLiveAlpha() const;
    float                  pinMorphIconAlpha() const;
    void                   renderPinMorph(PHLMONITOR monitor, const Time::steady_tp& now);
    std::optional<SPinMorph> pinMorph;
    PHLANIMVAR<float>        pinMorphProgress;
    std::unordered_map<std::string, CBox> pinMorphSourceBoxes; // last settled host boxes (card or rail)
    std::unordered_set<std::string>       pinMorphSourcePinned;
    // pin list drift (e.g. Super+Shift+T) → schedule rebuild without shotgun hooks
    bool                   reconcilePinnedFloatingWindows();
    // group create/dissolve has no EventBus hook → detect overview window-set drift
    bool                   reconcileOverviewWindows();
    bool                   windowChromePressed = false;
    // tab press: click = switch member; drag past threshold = drag-away (detach)
    PHLWINDOWREF           groupTabDragCandidate;
    PHLWINDOWREF           hoveredChromeWindow;
    std::unordered_map<std::string, Vector2D> rememberedFloatSizes; // window address → last overview float size
    void   renderContextLabels(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale);
    std::unordered_map<std::string, SP<Render::ITexture>> contextLabelTextures;
    // where the labels were drawn last frame (name → jump; pencil → rename)
    struct SContextLabelHit {
        CBox   name;
        CBox   pencil;
        size_t workspaceIdx = 0;
        int    context      = 0; // 1-based
    };
    std::vector<SContextLabelHit> contextLabelHits;
    std::optional<size_t>         contextLabelPressed;  // jump to workspace
    std::optional<int>            contextPencilPressed; // begin rename for this context
    void                          beginContextRename(int contextIndex);
    // special_tray: scratchpads as cards at a screen edge, in screen coordinates (not zoomed / panned)
    enum class ESpecialTrayEdge { Right, Left, Bottom };
    struct STrayCard {
        std::string  name;      // without the "special:" prefix
        PHLWORKSPACE workspace; // null for a configured name that does not exist yet
        // Render/FB rectangle (flat window contents). UI/dock/hit/outline use specialTrayVisualBox(box).
        CBox         box;
    };
    struct STrayPill {
        CBox pill;
        CBox text;
        CBox pencil; // rename (after the name)
        CBox grip;   // reorder handle after the pencil
    };
    ESpecialTrayEdge       specialTrayEdge() const; // right (default), left, or bottom
    bool                   specialTrayOnLeft() const { return specialTrayEdge() == ESpecialTrayEdge::Left; }
    bool                   specialTrayOnBottom() const { return specialTrayEdge() == ESpecialTrayEdge::Bottom; }
    bool                   specialTrayOnSide() const { return !specialTrayOnBottom(); }
    std::vector<STrayCard> specialTrayCards() const;
    float                  specialTrayLabelOffset() const;
    float                  specialTrayLabelBand() const;
    float                  specialTrayReserve() const;  // = reserveX (side trays); kept for older call sites
    float                  specialTrayReserveX() const; // logical px free on the left/right of the fitted grid
    float                  specialTrayReserveY() const; // logical px free below the fitted grid
    float                  specialTrayShownWidth() const;  // side: column width; bottom: 0
    float                  specialTrayShownHeight() const; // bottom: row height; side: 0
    float                  specialTrayDragScale(const Vector2D& cursorGlobal, float gridScale) const;
    bool                   specialTrayAutohide() const;
    void                   updateSpecialTrayReveal(const Vector2D& pointLocal);
    PHLANIMVAR<float>      trayReveal; // autohide: 0 hidden .. 1 shown
    std::optional<size_t>  specialTrayCardAt(const Vector2D& pointLocal) const;
    bool                   specialTrayBandAt(const Vector2D& pointLocal) const;
    CBox                   specialTrayBandBox() const;
    bool                   specialTrayBandPressed = false;
    PHLWINDOWREF           middleClickWindow; // pressed with the middle button: closed if released without moving
    Vector2D               middleClickStart;
    bool                   middleClickCloseWorkspace = false; // Shift+middle: close whole workspace on release
    CBox                   workspaceCloseBox(size_t workspaceIdx) const; // × on the card's top-right corner
    std::optional<size_t>  workspaceShowingClose() const; // card under cursor (or its protruding ×)
    bool                   workspaceCloseHovered(size_t workspaceIdx) const;
    std::optional<size_t>  workspaceCloseAt(const Vector2D& pointLocal) const;
    bool                   workspaceHasCloseableWindows(size_t workspaceIdx) const;
    void                   closeOverviewWorkspace(size_t workspaceIdx); // sendClose every window on the card
    void                   renderWorkspaceCloseButtons(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale);
    CBox                   specialTrayAddBox(const std::vector<STrayCard>& cards) const;
    // foreshortened on-screen bounds of a card (dock / + / labels hug this; flat render still uses card.box)
    float                  specialTrayPerspectiveDepth() const;
    CBox                   specialTrayVisualBox(const CBox& cardBox) const;
    bool                   specialTrayAddAt(const Vector2D& pointLocal) const;
    bool                   specialTrayAddPressed = false;
    bool                   specialTrayChromePressed = false; // × / pencil: swallow the matching release
    std::string            newSpecialWorkspaceName(const PHLWINDOW& window) const;
    CBox                   specialTrayWindowBox(const STrayCard& card, const PHLWINDOW& window) const;
    float                  specialTrayRenderScale(const STrayCard& card) const;
    std::vector<PHLWINDOW> specialTrayWindows(const STrayCard& card) const;
    PHLWINDOW              specialTrayWindowAt(const Vector2D& pointLocal) const;
    PHLWORKSPACE           ensureSpecialWorkspace(const STrayCard& card) const;
    void                   hideActiveSpecialWorkspace();
    void                   renderSpecialTray(PHLMONITOR monitor, const Time::steady_tp& now);
    // special_tray_perspective: draw window contents into a temp FB, then strip-blit with a taper
    // toward the screen centre. Icons / name pills stay flat on top. False → caller draws flat.
    enum class ETrayPerspectiveTaper { TowardLeft, TowardRight, TowardTop };
    bool                   renderSpecialTrayPerspective(PHLMONITOR monitor, const std::vector<CBox>& cards, float shrink,
                                                        ETrayPerspectiveTaper taper, const std::function<void()>& drawContents);
    SP<Render::IFramebuffer> trayPerspectiveFB;
    struct STrayIcon {
        PHLWINDOW            window; // the app's topmost window on the card
        SP<Render::ITexture> texture;
        CBox                 plate; // render px
        CBox                 icon;
    };
    std::vector<STrayIcon> specialTrayIcons(const STrayCard& card, const std::vector<PHLWINDOW>& windows) const;
    std::optional<std::pair<size_t, PHLWINDOW>> specialTrayIconAt(const Vector2D& pointLocal) const;
    STrayPill              specialTrayPill(const STrayCard& card, const Vector2D& textSize) const;
    CBox                   specialTrayCloseBox(const STrayCard& card) const; // × centred on the card's top-right corner
    std::optional<size_t>  specialTrayShowingClose() const; // card under cursor (or its protruding × / name pill)
    std::optional<size_t>  specialTrayGripAt(const Vector2D& pointLocal) const;
    std::optional<size_t>  specialTrayPencilAt(const Vector2D& pointLocal) const;
    std::optional<size_t>  specialTrayCloseAt(const Vector2D& pointLocal) const;
    std::optional<size_t>  hoveredSpecialTrayCard; // damage when the tray × should appear / disappear
    size_t                 specialTrayReorderInsertAt(const Vector2D& pointLocal, size_t from) const;
    void                   beginSpecialTrayReorder(size_t index);
    void                   updateSpecialTrayReorder();
    void                   finishSpecialTrayReorder(bool apply);
    void                   applySpecialTrayOrder(std::vector<std::string> order);
    void                   removeSpecialTrayCard(size_t index);
    void                   beginSpecialTrayRename(size_t index);
    void                   finishSpecialTrayRename(); // Enter: apply text; empty → anonymous scratch-N
    bool                   handleSpecialTrayRenameKey(xkb_keysym_t keysym); // true = consumed
    void                   renderSpecialTrayRenameOverlay(PHLMONITOR monitor, float alpha);
    void                   renameSpecialTrayCard(const std::string& oldName, const std::string& newName);
    bool                   specialTrayRenameBusy = false;
    int                    renameContextIndex    = 0; // 0 = special-tray rename; >0 = 1-based context rename
    std::string            specialTrayRenameOld;  // tray name or previous context name
    std::string            specialTrayRenameText; // field contents
    void                   renderSpecialTrayIcons(PHLMONITOR monitor, const STrayCard& card, const std::vector<PHLWINDOW>& windows, float alpha);
    std::optional<size_t>  specialTrayPressed;
    PHLWINDOWREF           specialTrayIconPressed;
    std::optional<size_t>  specialTrayReorderFrom; // grip or ALT+card: reorder pending / active
    std::optional<size_t>  specialTrayReorderInsert;
    bool                   specialTrayReorderActive = false;
    // shown once this overview is gone; by name, an empty scratchpad created earlier would be cleaned up by then
    std::string            pendingSpecialName;
    PHLWINDOWREF           pendingSpecialWindow; // focused there (clicked by its icon)
    void   renderWorkspaceLive(PHLMONITOR monitor, size_t workspaceIdx, size_t activeIdx, float workspacePitch, float renderScale, int wallpaperMode, const Time::steady_tp& now);
    bool   hasVisiblePrecomputedBlurWindow(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale) const;
    void   renderWindowLive(PHLMONITOR monitor, PHLWINDOW window, const CBox& windowBox, float renderScale, const Time::steady_tp& now, const CBox* workspaceBox = nullptr,
                             bool dragged = false, float alpha = 1.F, bool shadow = true);
    void   renderDraggedWindow(PHLMONITOR monitor, size_t activeIdx, float workspacePitch, float renderScale, const Time::steady_tp& now);
    void   renderPinnedFloatingWindows(PHLMONITOR monitor, float overviewScale, const Time::steady_tp& now);
    void   moveViewportWorkspace(bool up);
    void   trackpadSwipeLayout(const PHLWORKSPACE target, const double delta);
    void   trackpadSwipeWorkspace(const double delta);
    void   finishWorkspaceScrollFollow();
    double trackpadWorkspaceScrollOffset(PHLMONITOR monitor, float renderScale);
    bool   scrollStepAllowed(uint32_t timeMs);
    bool   selectOverviewWindow(PHLWINDOW window, size_t workspaceIdx, bool syncFocus = false);
    bool   selectWindowAtOverviewCursor(bool syncFocus = false);
    PHLWINDOW windowClosestToWorkspaceCenter(size_t workspaceIdx) const;
    void   rememberSelection(PHLWINDOW window);
    void   syncSelectionToViewport();
    void   syncFocusedSelection();
    size_t dragWorkspaceIndex(PHLWINDOW window) const;
    void   updateWorkspaceOverflow();
    CBox   workspaceOverviewVisibleBox(size_t workspaceIdx, const CBox& workspaceBox, float renderScale, PHLMONITOR monitor) const;
    Vector2D   workspaceOverviewOffset(size_t workspaceIdx, size_t activeIdx, float workspacePitch) const;
    Vector2D   workspaceOverviewLogicalOffset(size_t workspaceIdx, size_t activeIdx, float workspacePitch) const;
    Vector2D   workspaceGridCell(size_t workspaceIdx) const;
    std::optional<size_t> gridNeighbourWorkspace(size_t workspaceIdx, int dCol, int dRow) const;
    void       moveViewportToWorkspace(size_t workspaceIdx);
    void       ensureGridPlaceholders();
    void       moveGridViewport(int dCol, int dRow);
    void       beginGridPan();
    void       updateGridPan();
    void       endGridPan();
    void       updateDragEdgeScroll();
    // grid fit mode: zoom out and centre so the whole grid is visible ("Komplettansicht")
    float      targetOverviewScale() const;
    Vector2D   restingViewOffset() const;
    // complete view: fit occupied cells; optionally expand for a selected empty drop slot
    bool       workspaceHasVisibleWindows(size_t workspaceIdx) const;
    bool       gridFitOccupiedBounds(Vector2D& minCell, Vector2D& maxCell, bool includeSelectedEmpty = false) const;
    bool       gridFitShouldRetargetForSelection() const; // framing for selection differs from current view
    void       retargetGridFitIfNeeded();
    float      gridFitScale() const;
    Vector2D   gridFitViewOffset() const;
    // last occupied fit bounds — rebuild must not re-centre on every focus change
    bool       gridFitBoundsValid = false;
    Vector2D   gridFitLastMinCell;
    Vector2D   gridFitLastMaxCell;
    // continuous zoom (SUPER + CTRL + wheel): 0 = desktop, 1 = centred view, 2 = whole grid
    void       applyZoomLevel();
    void       finishZoom();
    float                            zoomLevel = 1.F;
    SP<CEventLoopTimer>              zoomSnapTimer;
    void       applyGridFit();
    void       setGridFitMode(bool fit);
    CBox       gridModeButtonBox(int button) const;
    CBox       gridZoomSliderTrack() const;
    void       setZoomFromSlider(double xLocal);
    std::optional<int> gridModeButtonAt(const Vector2D& pointLocal) const;
    void       renderGridModeButtons(PHLMONITOR monitor);
    CBox       highlightBoxFor(size_t workspaceIdx, size_t activeIdx, float workspacePitch, float renderScale, PHLMONITOR monitor) const;
    float      workspaceOverviewAlpha(size_t workspaceIdx) const;
    PHLWINDOW windowAtOverviewPoint(const Vector2D& point, size_t* workspaceIdx = nullptr) const;
    PHLWINDOW groupTabAtOverviewPoint(const Vector2D& point) const; // groupbar tab under point → member window
    PHLWINDOW windowAtOverviewCursor(size_t* workspaceIdx = nullptr);
    PHLWINDOW windowAtOverviewCursorOnWorkspace(size_t workspaceIdx, const PHLWINDOW& ignoredWindow = nullptr, CBox* windowBox = nullptr) const;
    CDropIndicator::SDropAnchor dropAnchorAtOverviewCursorOnWorkspace(size_t workspaceIdx, const PHLWINDOW& ignoredWindow = nullptr,
                                                                      CScrollOverview* dragContext = nullptr);
    PHLWORKSPACE workspaceAtOverviewPoint(const Vector2D& point, size_t* workspaceIdx = nullptr) const;
    PHLWORKSPACE workspaceAtOverviewDropPoint(const Vector2D& point, size_t* workspaceIdx = nullptr, const PHLWINDOW& draggedWindow = nullptr) const;
    PHLWORKSPACE workspaceAtOverviewCursor(size_t* workspaceIdx = nullptr) const;
    Vector2D  overviewPointToGlobal(size_t workspaceIdx, const Vector2D& pointLocal) const;
    CBox      draggedWindowBox(size_t workspaceIdx) const;
    CBox      draggedWindowBoxFor(PHLWINDOW window, size_t workspaceIdx, const Vector2D& pointLocal, const Vector2D& grabRatio) const;
    CBox      draggedWindowGlobalBox() const;
    void      refreshDragOriginalOverviewBoxes();
    void                        clearDragPending();
    void                        beginWindowDrag(PHLWINDOW window);
    std::optional<SWindowDragSnapshot> snapshotNativeWindowDrag(Layout::Supplementary::CDragStateController* dragController,
                                                                 PHLWINDOW expectedWindow) const;
    void initializeWindowDrag(const SWindowDragSnapshot& snapshot, bool adoptedFromNative, bool crossMonitorDrag);
    void                        ensureDragDestinationOverview();
    void                        updateWindowDrag();
    void                        endWindowDrag();
    void                        finishWindowDragSession(const SP<IOverview>& persistentDestination = {});
    void                        cancelWindowDrag();
    CBox      resizedWindowBox() const;
    void      beginWindowResize();
    void      updateWindowResize();
    void      endWindowResize();
    void      updateScrollingPan();
    void      beginScrollingPan(PHLWORKSPACE workspace);
    void      endScrollingPan();
    void      focusMostVisibleScrollingWindow(const PHLWORKSPACE& workspace);
    bool      moveScrollingColumnSelection(bool next);
    bool      moveScrollingStackSelection(bool next);
    void   forceSurfaceVisibility(SP<CWLSurfaceResource> surface);
    void   forceWindowSurfaceVisibility(PHLWINDOW window);
    void   forceWindowVisible(PHLWINDOW window);
    void   forceLayersAboveFullscreen();
    void   restoreForcedSurfaceVisibility();
    void   restoreForcedWindowVisibility();
    void   restoreForcedLayerVisibility();
    void   applyWorkspaceAnimationOverrides();
    void   restoreWorkspaceAnimationOverrides();
    void   forceWorkspaceAlphaVisible();
    void   forceWorkspaceWindowsDecoRecalc(const PHLWORKSPACE& workspace);
    void   emitFullscreenVisibilityState(PHLWINDOW window, bool hideFullscreen);
    void   applyInputConfigOverrides();
    void   restoreInputConfigOverrides();
    void   transferSharedStateOwnership();
    size_t activeWorkspaceIndex() const;
    bool   isSelectedWorkspace(const PHLWORKSPACE& workspace) const;
    void   sendOverviewFrameCallbacks(const Time::steady_tp& now);
    bool   isVisibleRealtimePreviewWindow(const PHLWINDOW& window) const;
    bool   hasRunningWorkspaceAnimation() const;
    bool   shouldAllowRealtimePreviewFrame() const;
    void   scheduleMinimumPreviewFrame();
    void   schedulePreviewFrameAfter(std::chrono::milliseconds delay);
    void   scheduleRealtimePreviewFrame();
    void   releaseInputListeners();
    void   scheduleCloseRemoval();
    void   activateSubmapIfConfigured();
    void   restoreSubmapIfActive();
    bool   dispatchSubmapMouseClick(uint32_t button);
    static int realtimePreviewTimerCallback(void* data);

    size_t viewportCurrentWorkspace = 0;
    bool   rebuildPending           = false;
    bool   overviewBlurDirty        = true;
    bool   backdropBlurDirty        = true;
    bool   overviewBlurStateValid   = false;
    float  lastOverviewBlurScale    = 1.F;
    int    lastBackdropWallpaperMode = -1;
    std::vector<std::pair<const void*, uint32_t>> lastBackdropWallpaperStack;
    Vector2D lastOverviewBlurViewOffset = Vector2D{};
    SP<Render::IFramebuffer> backdropBlurFB;

    struct SWorkspaceImage {
        PHLWORKSPACE              pWorkspace;
        std::vector<PHLWINDOWREF> windows;
        float                     overflowLeft   = 0.F;
        float                     overflowRight  = 0.F;
        float                     overflowTop    = 0.F;
        float                     overflowBottom = 0.F;
    };

    struct SWorkspaceInsertTransition {
        bool                             active              = false;
        std::string                            transitionWorkspaceKey = "";
        bool                             transitionFadeIn   = true;
        std::unordered_map<std::string, float> oldRelativeOffsets;
        std::unordered_map<std::string, float> newRelativeOffsets;
        float                            transitionOldRelativeOffset = 0.F;
    };

    Vector2D                         lastMousePosLocal = Vector2D{}; // monitor-local pixel space

    PHLWINDOWREF                     closeOnWindow;
    PHLWINDOWREF                     dragActiveWindow;
    PHLWORKSPACEREF                  dragOriginalWorkspace;
    std::vector<WP<IOverview>>                    dragTransientOverviews;
    PHLWORKSPACEREF                  scrollingPanWorkspace;
    PHLWINDOWREF                     scrollingPanInitialWindow;
    PHLWINDOWREF                     resizePendingWindow;
    PHLWINDOWREF                     resizeActiveWindow;

    Vector2D                         dragStartMouseLocal   = Vector2D{};
    Vector2D                         dragGrabOffsetLocal   = Vector2D{};
    Vector2D                         dragGrabRatio         = Vector2D{0.5, 0.5};
    Vector2D                         dragOriginalFloatSize = Vector2D{};
    Vector2D                         dragOriginalTapeTranslation = Vector2D{};
    Vector2D                         resizeStartMouseLocal = Vector2D{};
    Vector2D                         resizeLastMouseLocal  = Vector2D{};
    Vector2D                         scrollingPanLastMouseLocal = Vector2D{};
    CBox                             dragOriginalBox            = CBox{};
    CBox                             dragOriginalVisualBox      = CBox{};
    CBox                             dragOriginalOverviewBox    = CBox{};
    CBox                             dragOriginalOverviewHitbox = CBox{};
    CBox                             resizeOriginalBox          = CBox{};
    std::string                      focusSyncedFromWorkspaceKey       = "";
    size_t                           resizeWorkspaceIdx     = 0;
    Layout::eRectCorner              resizeCorner           = Layout::CORNER_NONE;
    bool                             dragPendingPrimary    = false;
    bool                                          dragCancelledAwaitingRelease      = false;
    bool                             resizePointerDown     = false;
    bool                             scrollingPanPointerDown = false;
    bool                             submapMouseClickPending = false;
    bool                             dragStartedTiled      = false;
    bool                             dragAdoptedFromNative = false;
    bool                             dragCrossMonitor      = false;
    bool                             emittingFullscreenVisibilityState = false;
    bool                             inputConfigOverridden = false;
    bool                             realtimePreviewTimerArmed = false;
    bool                             realtimePreviewFrameQueued = false;
    bool                             selectedWorkspaceFramePending = false;
    bool                             inputFramePending = false;
    bool                             sendingOverviewFrameCallbacks = false;
    bool                             usesSubmapKeybinds = false;
    bool                             submapActive = false;
    uint32_t                         submapMouseClickButton = 0;
    std::string                      previousSubmapName;
    int                              previousNoWarps = 0;
    int                              previousWarpOnChangeWorkspace = 0;
    int                              previousWarpOnToggleSpecial = 0;
    int                              previousWarpBackAfterNonMouseInput = 0;
    int                              previousFollowMouse = 0;

    std::vector<SP<SWorkspaceImage>> images;
    std::vector<PHLWINDOWREF>        pinnedFloatingWindows;
    // Selectors distinguish numbered, named, and special workspace identities.
    std::unordered_map<std::string, PHLWINDOWREF> rememberedSelection;
    SWorkspaceInsertTransition       workspaceInsertTransition;
    PHLWORKSPACEREF                  pendingRemovedWorkspace;
    ScrollOverview::Config::ELayout  layout = ScrollOverview::Config::ELayout::VERTICAL;
    bool                             grid   = false;
    bool                             gridContextsAsColumns = false; // grid_orientation = columns
    // empty workspaces created for grid mode; persistent while the overview is open
    std::vector<PHLWORKSPACE>        gridPlaceholders;

    struct SForcedSurfaceVisibility {
        WP<CWLSurfaceResource> surface;
        CRegion               visibleRegion;
    };
    std::vector<SForcedSurfaceVisibility> forcedSurfaceVisibility;

    struct SForcedWindowVisibility {
        PHLWINDOWREF window;
        bool         hidden = false;
    };
    std::vector<SForcedWindowVisibility> forcedWindowVisibility;

    struct SForcedLayerVisibility {
        PHLLSREF layer;
        bool     aboveFullscreen = true;
        float    alpha           = 1.F;
    };
    std::vector<SForcedLayerVisibility> forcedLayerVisibility;

    struct SWorkspaceAnimationConfig {
        std::string                                      name;
        Hyprutils::Animation::SAnimationPropertyConfig   config;
    };
    std::vector<SWorkspaceAnimationConfig> savedWorkspaceAnimationConfigs;
    bool                                   workspaceAnimationsOverridden = false;
    bool                                   sharedStateOwner = false;

    PHLWORKSPACE                     startedOn;

    PHLANIMVAR<float>                scale;
    PHLANIMVAR<Vector2D>             viewOffset;
    PHLANIMVAR<float>                workspaceInsertProgress;
    PHLANIMVAR<float>                workspaceInsertFadeProgress;
    // highlight_selected: wallpaper + shadow slide from the previously selected card to the selected one
    PHLANIMVAR<float>                highlightProgress;
    // transition_bezier: own curve for viewOffset / highlight, instead of the (possibly springy) windowsMove
    SP<Hyprutils::Animation::SAnimationPropertyConfig> workspaceTransitionConfig;
    // zoom (open/close) and move (inside the overview) configs, and view_switch_*: centred <-> whole-grid view
    SP<Hyprutils::Animation::SAnimationPropertyConfig> zoomAnimationConfig, moveAnimationConfig, viewSwitchConfig;
    void                             useViewSwitchAnimation(bool viewSwitch);
    PHLWORKSPACEREF                  highlightFrom, highlightTo;
    SP<Hyprutils::Animation::SAnimationPropertyConfig> workspaceInsertFadeConfig;
    SP<Hyprutils::Animation::SAnimationPropertyConfig> workspaceRemoveFadeConfig;
    Time::steady_tp                  lastRealtimePreviewFrame = {};
    Time::steady_tp                  realtimePreviewTimerDue = {};
    wl_event_source*                 realtimePreviewTimer = nullptr;
    wl_event_source*                 closeRemovalIdle = nullptr;

    bool                             closing = false;
    bool                             closeApplied = false; // close() has run its teardown; guards against double-invocation
    bool                                               closeRemovalPending = false;

    CHyprSignalListener             mouseMoveHook;
    CHyprSignalListener             mouseButtonHook;
    CHyprSignalListener             touchMoveHook;
    CHyprSignalListener             touchDownHook;
    CHyprSignalListener             mouseAxisHook;
    CHyprSignalListener             windowOpenHook;
    CHyprSignalListener             windowCloseHook;
    CHyprSignalListener             windowMoveHook;
    CHyprSignalListener             windowActiveHook;
    CHyprSignalListener             windowFullscreenHook;
    CHyprSignalListener             keyboardKeyHook;
    CHyprSignalListener                                dragKeyboardKeyHook;
    CHyprSignalListener             workspaceCreatedHook;
    CHyprSignalListener             workspaceRemovedHook;

    bool                             swipe = false;

    uint32_t                         lastScrollStepTimeMs = 0;      // event time of the last discrete scroll step, for scroll_event_delay throttling

    double                           trackpadScrollAccum          = 0.0;
    Vector2D                         trackpadGridAccum;             // grid: finger travel towards the next column (x) / row (y)
    bool                             trackpadWorkspaceFollowing   = false;
    bool                             trackpadTapeFollowing        = false;
    bool                             trackpadGestureSettlePending = false;
    double                           trackpadGestureSettleOffset  = 0.0;
    // grid mode: free 2D panning with the middle mouse button, snapping to the nearest workspace on release
    bool                             gridPanActive        = false;
    Vector2D                         gridPanStartMouse;
    Vector2D                         gridPanStartOffset;
    bool                             gridPanSettlePending = false;
    Vector2D                         gridPanSettleOffset;
    // grid mode: holding a dragged window at a screen edge steps the viewport to the neighbouring workspace
    SP<CEventLoopTimer>              dragEdgeTimer;
    int                              dragEdgeCol = 0, dragEdgeRow = 0;
    bool                             gridModeButtonPressed = false;
    bool                             gridSliderDragging    = false;
    PHLWORKSPACEREF                  hoveredWorkspace;

    friend class CScrollOverviewPassElement;
    friend void removeOverview(IOverview* overview);
};

// Hyprland fires scroll binds (mouse_up/mouse_down/...) for wheels only. Turns modified trackpad scrolling outside an
// overview into those binds, one per trackpad_scroll_distance of finger travel. Returns true if the event was used.
bool translateTrackpadScrollToBind(const IPointer::SAxisEvent& event);
