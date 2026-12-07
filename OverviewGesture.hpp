#pragma once

#include <hyprland/src/managers/input/trackpad/gestures/ITrackpadGesture.hpp>
#include "IOverview.hpp"

class COverviewGesture : public ITrackpadGesture {
  public:
    COverviewGesture()              = default;
    ~COverviewGesture() override = default;

    void begin(const ITrackpadGesture::STrackpadGestureBegin& e) override;
    void update(const ITrackpadGesture::STrackpadGestureUpdate& e) override;
    void end(const ITrackpadGesture::STrackpadGestureEnd& e) override;

  private:
    float m_lastDelta   = 0.F;
    bool  m_firstUpdate = false;
    WP<IOverview> m_overview;
};

// Continuous zoom on a pinch, like SUPER + CTRL + scroll: pinching in zooms out from the desktop to the centred view
// and on to the whole grid, spreading zooms back in and closes the overview at the desktop. gesture_distance of
// pinch travel is one zoom level.
class COverviewZoomGesture : public ITrackpadGesture {
  public:
    COverviewZoomGesture()           = default;
    ~COverviewZoomGesture() override = default;

    void begin(const ITrackpadGesture::STrackpadGestureBegin& e) override;
    void update(const ITrackpadGesture::STrackpadGestureUpdate& e) override;
    void end(const ITrackpadGesture::STrackpadGestureEnd& e) override;

  private:
    PHLMONITORREF m_monitor;
};
