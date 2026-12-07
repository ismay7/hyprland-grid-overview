#include "OverviewGesture.hpp"

#include "scrollOverview.hpp"
#include "OverviewOpen.hpp"

#include <algorithm>
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/output/Monitor.hpp>

void COverviewGesture::begin(const ITrackpadGesture::STrackpadGestureBegin& e) {
    ITrackpadGesture::begin(e);

    m_lastDelta   = 0.F;
    m_firstUpdate = true;

    const auto MONITOR  = Desktop::focusState()->monitor();
    if (!MONITOR)
        return;

    const auto [overview, created] = openOverview(MONITOR, true);
    if (!overview)
        return;

    if (!created) {
        overview->selectHoveredWorkspace();
        overview->setClosing(true);
    } else if (auto* const scrollOverview = dynamic_cast<CScrollOverview*>(overview.get()))
        scrollOverview->beginGestureOpen();

    m_overview          = overview;
    g_pScrollOverview = overview;
}

void COverviewGesture::update(const ITrackpadGesture::STrackpadGestureUpdate& e) {
    const auto OVERVIEW = m_overview.lock();
    if (!OVERVIEW)
        return;

    if (m_firstUpdate) {
        m_firstUpdate = false;
        return;
    }

    m_lastDelta += distance(e);

    if (m_lastDelta <= 0.01) // plugin will crash if swipe ends at <= 0
        m_lastDelta = 0.01;

    OVERVIEW->onSwipeUpdate(m_lastDelta);
}

void COverviewGesture::end(const ITrackpadGesture::STrackpadGestureEnd& e) {
    const auto OVERVIEW = m_overview.lock();
    if (OVERVIEW)
        OVERVIEW->onSwipeEnd();

    // Re-check the same instance since onSwipeEnd can finish its close.
    if (std::ranges::find(scrollOverviews(), OVERVIEW) != scrollOverviews().end())
        OVERVIEW->resetSwipe();
    m_overview.reset();
}

void COverviewZoomGesture::begin(const ITrackpadGesture::STrackpadGestureBegin& e) {
    ITrackpadGesture::begin(e);
    m_monitor = Desktop::focusState()->monitor();
}

void COverviewZoomGesture::update(const ITrackpadGesture::STrackpadGestureUpdate& e) {
    // Hyprland reports pinch travel as progress in the direction the gesture started with (spreading = PINCH_IN,
    // fingers together = PINCH_OUT). Positive here = fingers together = zoom out.
    const float DISTANCE = e.direction == TRACKPAD_GESTURE_DIR_PINCH_IN ? -distance(e) : distance(e);
    const auto  MONITOR  = m_monitor.lock();
    if (!MONITOR || DISTANCE == 0.F)
        return;

    auto* overview = dynamic_cast<CScrollOverview*>(scrollOverviewForMonitor(MONITOR).get());
    if (!overview) {
        // spreading on the desktop has nothing to zoom into
        if (DISTANCE < 0.F)
            return;
        overview = dynamic_cast<CScrollOverview*>(openOverview(MONITOR, true).overview.get());
        if (!overview)
            return;
        g_pScrollOverview = scrollOverviewForMonitor(MONITOR);
    }

    // zoomStep counts wheel notches of zoom_step levels each
    const float LEVELS = DISTANCE / sc<float>(ScrollOverview::Config::getGestureDistance(MONITOR));
    const float STEP   = std::clamp(ScrollOverview::Config::getValue<float>("plugin:gridoverview:zoom_step", MONITOR), 0.01F, 2.F);
    overview->zoomStep(LEVELS / STEP);
}

void COverviewZoomGesture::end(const ITrackpadGesture::STrackpadGestureEnd& e) {
    // zoomStep's snap timer settles the zoom (or closes at the desktop) once the fingers rest
    m_monitor.reset();
}
