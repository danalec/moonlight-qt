#include "input.h"

#include <Limelight.h>
#include "SDL_compat.h"
#include "streaming/streamutils.h"

#include <QtGlobal>

#include <climits>
#include <cmath>

#ifdef Q_OS_WIN32
#include <qt_windows.h>
#ifndef SPI_GETWHEELSCROLLCHARS
#define SPI_GETWHEELSCROLLCHARS 0x006C
#endif
#ifndef WHEEL_PAGESCROLL
#define WHEEL_PAGESCROLL UINT_MAX
#endif
#endif

void SdlInputHandler::notifyMouseLeave()
{
    if (m_AbsoluteMouseMode && isCaptureActive()) {
        // NB: Not using SDL_GetGlobalMouseState() because we want our state not the system's
        Uint32 mouseState = SDL_GetMouseState(nullptr, nullptr);
        bool buttonDown = false;
        for (Uint32 button = SDL_BUTTON_LEFT; button <= SDL_BUTTON_X2; button++) {
            if (mouseState & SDL_BUTTON(button)) {
                buttonDown = true;
                break;
            }
        }

        if (buttonDown) {
            if (m_NeedsManualCaptureOnLeave) {
                // SDL on Windows doesn't send the mouse button up until the mouse re-enters the window
                // after leaving it. This breaks some of the Aero snap gestures, so we'll capture it to
                // allow us to receive the mouse button up events later.
                //
                // On macOS and X11, capturing the mouse allows us to receive mouse motion outside the
                // window (button up already worked without capture).
                SDL_CaptureMouse(SDL_TRUE);
            }
        }
        else if (m_MouseWasInVideoRegion) {
            // Ensure the cursor is visible immediately when leaving a borderless/windowed
            // stream onto another monitor or taskbar without holding a button.
            SDL_ShowCursor(SDL_ENABLE);
            m_MouseWasInVideoRegion = false;
        }
    }
}

void SdlInputHandler::handleMouseButtonEvent(SDL_MouseButtonEvent* event)
{
    int button;

    if (event->which == SDL_TOUCH_MOUSEID) {
        // Ignore synthetic mouse events
        return;
    }
    else if (!isCaptureActive()) {
        if (event->button == SDL_BUTTON_LEFT && event->state == SDL_RELEASED &&
                isMouseInVideoRegion(event->x, event->y)) {
            // Capture the mouse again if clicked when unbound.
            // We start capture on left button released instead of
            // pressed to avoid sending an errant mouse button released
            // event to the host when clicking into our window (since
            // the pressed event was consumed by this code).
            setCaptureActive(true);
        }

        // Not capturing
        return;
    }
    else if (m_AbsoluteMouseMode && !isMouseInVideoRegion(event->x, event->y) && event->state == SDL_PRESSED) {
        // Ignore button presses outside the video region, but allow button releases
        return;
    }

    switch (event->button)
    {
        case SDL_BUTTON_LEFT:
            button = BUTTON_LEFT;
            break;
        case SDL_BUTTON_MIDDLE:
            button = BUTTON_MIDDLE;
            break;
        case SDL_BUTTON_RIGHT:
            button = BUTTON_RIGHT;
            break;
        case SDL_BUTTON_X1:
            button = BUTTON_X1;
            break;
        case SDL_BUTTON_X2:
            button = BUTTON_X2;
            break;
        default:
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Unhandled button event: %d",
                        event->button);
            return;
    }

    if (m_SwapMouseButtons) {
        if (button == BUTTON_RIGHT)
            button = BUTTON_LEFT;
        else if (button == BUTTON_LEFT)
            button = BUTTON_RIGHT;
    }

    LiSendMouseButtonEvent(event->state == SDL_PRESSED ?
                               BUTTON_ACTION_PRESS :
                               BUTTON_ACTION_RELEASE,
                           button);
}

void SdlInputHandler::handleMouseMotionEvent(SDL_MouseMotionEvent* event)
{
    if (!isCaptureActive()) {
        // Not capturing
        return;
    }
    else if (event->which == SDL_TOUCH_MOUSEID) {
        // Ignore synthetic mouse events
        return;
    }

    // Batch all pending mouse motion events to save CPU time
    Sint32 x = event->x, y = event->y, xrel = event->xrel, yrel = event->yrel;
    SDL_Event nextEvent;
    while (SDL_PeepEvents(&nextEvent, 1, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEMOTION) > 0) {
        event = &nextEvent.motion;

        // Ignore synthetic mouse events
        if (event->which != SDL_TOUCH_MOUSEID) {
            x = event->x;
            y = event->y;
            xrel += event->xrel;
            yrel += event->yrel;
        }
    }

    // We should not reference the original event anymore
    event = nullptr;

    if (m_AbsoluteMouseMode) {
        int windowWidth, windowHeight;
        SDL_GetWindowSize(m_Window, &windowWidth, &windowHeight);

        SDL_Rect src, dst;
        bool mouseInVideoRegion;

        src.x = src.y = 0;
        src.w = m_StreamWidth;
        src.h = m_StreamHeight;

        dst.x = dst.y = 0;
        dst.w = windowWidth;
        dst.h = windowHeight;

        // Use the stream and window sizes to determine the video region
        StreamUtils::scaleSourceToDestinationSurface(&src, &dst);

        mouseInVideoRegion = isMouseInVideoRegion(x, y, windowWidth, windowHeight);

        // Clamp motion to the video region
        x = qMin(qMax(x - dst.x, 0), dst.w);
        y = qMin(qMax(y - dst.y, 0), dst.h);

        // Send the mouse position update if one of the following is true:
        // a) it is in the video region now
        // b) it just left the video region (to ensure the mouse is clamped to the video boundary)
        // c) a mouse button is still down from before the cursor left the video region (to allow smooth dragging)
        Uint32 buttonState = SDL_GetMouseState(nullptr, nullptr);
        if (buttonState == 0) {
            if (m_PendingMouseButtonsAllUpOnVideoRegionLeave) {
                if (m_NeedsManualCaptureOnLeave) {
                    // Stop capturing the mouse now
                    SDL_CaptureMouse(SDL_FALSE);
                }
                m_PendingMouseButtonsAllUpOnVideoRegionLeave = false;
            }
        }
        if (mouseInVideoRegion || m_MouseWasInVideoRegion || m_PendingMouseButtonsAllUpOnVideoRegionLeave) {
            LiSendMousePositionEvent((short)x, (short)y, dst.w, dst.h);
        }

        // Adjust the cursor visibility if applicable
        if (mouseInVideoRegion ^ m_MouseWasInVideoRegion) {
            SDL_ShowCursor((mouseInVideoRegion && m_MouseCursorCapturedVisibilityState == SDL_DISABLE) ? SDL_DISABLE : SDL_ENABLE);
            if (!mouseInVideoRegion && buttonState != 0) {
                // If we still have a button pressed on leave, wait for that to come up
                // before we stop sending mouse position events.
                m_PendingMouseButtonsAllUpOnVideoRegionLeave = true;
            }
        }

        m_MouseWasInVideoRegion = mouseInVideoRegion;
    }
    else {
        LiSendMouseMoveEvent(xrel, yrel);
    }
}

void SdlInputHandler::refreshSystemScrollScale()
{
    float prevX = m_ScrollScaleX;
    float prevY = m_ScrollScaleY;

    if (m_MouseScrollSpeed > 0) {
        float scale = qBound(25, m_MouseScrollSpeed, 1000) / 100.0f;
        m_ScrollScaleX = scale;
        m_ScrollScaleY = scale;
        return;
    }

#ifdef Q_OS_WIN32
    auto queryScrollScale = [](UINT spiAction) -> float {
        UINT value = 3;
        if (SystemParametersInfoW(spiAction, 0, &value, 0)) {
            if (value == WHEEL_PAGESCROLL) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Windows wheel page-scroll mode active; falling back to 1.00x scroll scale");
                return 1.0f;
            }
            if (value > 0) {
                return static_cast<float>(value) / 3.0f;
            }
        }
        return 1.0f;
    };

    m_ScrollScaleY = queryScrollScale(SPI_GETWHEELSCROLLLINES);
    m_ScrollScaleX = queryScrollScale(SPI_GETWHEELSCROLLCHARS);
#else
    m_ScrollScaleX = 1.0f;
    m_ScrollScaleY = 1.0f;
#endif

    if (m_ScrollScaleX != prevX || m_ScrollScaleY != prevY) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Updated mouse scroll scale: Y=%.2fx X=%.2fx",
                    m_ScrollScaleY, m_ScrollScaleX);
    }
}

void SdlInputHandler::sendScaledScrollEvent(float preciseDelta, float scale, float& remainder, bool horizontal)
{
    if (m_ReverseScrollDirection) {
        preciseDelta = -preciseDelta;
    }

#ifdef Q_OS_DARWIN
    // HACK: Clamp the scroll values on macOS to prevent OS scroll acceleration
    // from generating wild scroll deltas when scrolling quickly.
    preciseDelta = SDL_clamp(preciseDelta, -1.0f, 1.0f);
#endif

    float scaledDelta = preciseDelta * 120.0f * scale; // WHEEL_DELTA
    if ((remainder > 0.0f && scaledDelta < 0.0f) || (remainder < 0.0f && scaledDelta > 0.0f)) {
        remainder = 0.0f;
    }

    float totalDelta = scaledDelta + remainder;
    long roundedDelta = std::lround(totalDelta);
    remainder = totalDelta - static_cast<float>(roundedDelta);

    while (roundedDelta != 0) {
        long clamped = qBound(static_cast<long>(-SHRT_MAX), roundedDelta, static_cast<long>(SHRT_MAX));
        short chunk = static_cast<short>(clamped);
        if (horizontal) {
            LiSendHighResHScrollEvent(chunk);
        }
        else {
            LiSendHighResScrollEvent(chunk);
        }
        roundedDelta -= chunk;
    }
}

void SdlInputHandler::handleMouseWheelEvent(SDL_MouseWheelEvent* event)
{
    if (!isCaptureActive()) {
        // Not capturing
        return;
    }
    else if (event->which == SDL_TOUCH_MOUSEID) {
        // Ignore synthetic mouse events
        return;
    }

    if (m_AbsoluteMouseMode) {
        int mouseX, mouseY;
        SDL_GetMouseState(&mouseX, &mouseY);
        if (!isMouseInVideoRegion(mouseX, mouseY)) {
            // Ignore scroll events outside the video region
            return;
        }
    }

#if SDL_VERSION_ATLEAST(2, 0, 18)
    if (event->preciseY != 0.0f) {
        sendScaledScrollEvent(event->preciseY, m_ScrollScaleY, m_ScrollRemainderY, false);
    }

    if (event->preciseX != 0.0f) {
        sendScaledScrollEvent(event->preciseX, m_ScrollScaleX, m_ScrollRemainderX, true);
    }
#else
    if (event->y != 0) {
        sendScaledScrollEvent(static_cast<float>(event->y), m_ScrollScaleY, m_ScrollRemainderY, false);
    }

    if (event->x != 0) {
        sendScaledScrollEvent(static_cast<float>(event->x), m_ScrollScaleX, m_ScrollRemainderX, true);
    }
#endif
}

bool SdlInputHandler::isMouseInVideoRegion(int mouseX, int mouseY, int windowWidth, int windowHeight)
{
    SDL_Rect src, dst;

    if (windowWidth < 0 || windowHeight < 0) {
        SDL_GetWindowSize(m_Window, &windowWidth, &windowHeight);
    }

    src.x = src.y = 0;
    src.w = m_StreamWidth;
    src.h = m_StreamHeight;

    dst.x = dst.y = 0;
    dst.w = windowWidth;
    dst.h = windowHeight;

    // Use the stream and window sizes to determine the video region
    StreamUtils::scaleSourceToDestinationSurface(&src, &dst);

    return (mouseX >= dst.x && mouseX <= dst.x + dst.w) &&
           (mouseY >= dst.y && mouseY <= dst.y + dst.h);
}

void SdlInputHandler::updatePointerRegionLock()
{
    // Pointer region lock is irrelevant in relative mouse mode
    if (SDL_GetRelativeMouseMode()) {
        return;
    }

    // Our pointer lock behavior tracks with the fullscreen mode unless the user has
    // toggled it themselves using the keyboard shortcut. If that's the case, they
    // have full control over it and we don't touch it anymore.
    if (!m_PointerRegionLockToggledByUser) {
        // Lock the pointer in true full-screen mode or in any fullscreen mode when only a single monitor is present,
        // unless the user chose to keep the cursor unlocked in windowed/borderless modes.
        Uint32 fullscreenFlags = SDL_GetWindowFlags(m_Window) & SDL_WINDOW_FULLSCREEN_DESKTOP;
        m_PointerRegionLockActive = (fullscreenFlags == SDL_WINDOW_FULLSCREEN) ||
                                    (fullscreenFlags != 0 && !m_UnlockMouseInWindowed && SDL_GetNumVideoDisplays() == 1);
    }

    // If region lock is enabled, grab the cursor so it can't accidentally leave our window.
    if (isCaptureActive() && m_PointerRegionLockActive) {
#if SDL_VERSION_ATLEAST(2, 0, 18)
        SDL_Rect src, dst;

        src.x = src.y = 0;
        src.w = m_StreamWidth;
        src.h = m_StreamHeight;

        dst.x = dst.y = 0;
        SDL_GetWindowSize(m_Window, &dst.w, &dst.h);

        // Use the stream and window sizes to determine the video region
        StreamUtils::scaleSourceToDestinationSurface(&src, &dst);

        // SDL 2.0.18 lets us lock the cursor to a specific region
        SDL_SetWindowMouseRect(m_Window, &dst);
#elif SDL_VERSION_ATLEAST(2, 0, 15)
        // SDL 2.0.15 only lets us lock the cursor to the whole window
        SDL_SetWindowMouseGrab(m_Window, SDL_TRUE);
#else
        SDL_SetWindowGrab(m_Window, SDL_TRUE);
#endif
    }
    else {
        // Allow the cursor to leave the bounds of our video region or window
#if SDL_VERSION_ATLEAST(2, 0, 18)
        SDL_SetWindowMouseRect(m_Window, nullptr);
#elif SDL_VERSION_ATLEAST(2, 0, 15)
        SDL_SetWindowMouseGrab(m_Window, SDL_FALSE);
#else
        SDL_SetWindowGrab(m_Window, SDL_FALSE);
#endif
    }
}
