#ifndef VERSE_STRIKE_FPSCONTROLLER_H
#define VERSE_STRIKE_FPSCONTROLLER_H

#include <osg/Math>
#include <osg/observer_ptr>
#include <osgViewer/Viewer>
#include <osgViewer/GraphicsWindow>
#include <osgGA/GUIEventHandler>
#include <cctype>
#include <cmath>

namespace game
{
    /** First-person input handler: WASD move + mouse look, Space = jump,
        Shift = sprint, LMB / F / Ctrl = fire, ESC = quit.
        Mouse-look uses relative deltas (not a hard-coded screen centre) so it
        works with DPI scaling and any mouse-coordinate transform. */
    class FpsController : public osgGA::GUIEventHandler
    {
    public:
        FpsController()
          : _yaw(osg::PI_2), _pitch(0.0f), _sensitivity(0.0022f),
            _captured(false), _hasLast(false), _lastX(0.0f), _lastY(0.0f),
            _sprint(false), _fireRequest(false), _jumpRequest(false)
        { for (int i = 0; i < 4; ++i) _keys[i] = false; }

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
        {
            osgViewer::View* view = dynamic_cast<osgViewer::View*>(&aa);
            resolveWindow(ea, view);  // the pipeline's master camera has no GraphicsContext;
                                      // window events carry their own context instead
            switch (ea.getEventType())
            {
            case osgGA::GUIEventAdapter::PUSH:
                if (ea.getButtonMask() & osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON)
                    _fireRequest = true;
                setCaptured(true);
                return true;
            case osgGA::GUIEventAdapter::MOVE:
            case osgGA::GUIEventAdapter::DRAG:
                if (!_captured) setCaptured(true);  // no click needed to start looking
                if (_captured) return updateMouse(ea);
                break;
            case osgGA::GUIEventAdapter::KEYDOWN:
                {
                    // IME (e.g. Chinese input methods) can deliver key=0 for
                    // letter keys; the unmodified key still carries the symbol
                    int key = ea.getKey(), raw = ea.getUnmodifiedKey();
                    if (key == 0) key = raw;
                    applyKey(key, true);
                    if (key == 'f' || key == 'F' || raw == 'f' || raw == 'F')
                        _fireRequest = true;
                    if (key == osgGA::GUIEventAdapter::KEY_Escape)
                    {
                        osgViewer::Viewer* v = dynamic_cast<osgViewer::Viewer*>(&aa);
                        if (v) v->setDone(true);
                    }
                }
                break;
            case osgGA::GUIEventAdapter::KEYUP:
                {
                    int key = ea.getKey(), raw = ea.getUnmodifiedKey();
                    if (key == 0) key = raw;
                    applyKey(key, false);
                }
                break;
            default: break;
            }
            return false;
        }

        /** Horizontal wish direction (length <= 1) computed from the camera yaw */
        osg::Vec3 wishDirection() const
        {
            osg::Vec3 forward(cosf(_yaw), sinf(_yaw), 0.0f);
            osg::Vec3 right(forward.y(), -forward.x(), 0.0f);
            osg::Vec3 wish = forward * (_keys[0] ? 1.0f : (_keys[1] ? -1.0f : 0.0f))
                           + right * (_keys[3] ? 1.0f : (_keys[2] ? -1.0f : 0.0f));
            if (wish.length() > 1.0f) wish.normalize();
            return wish;
        }

        /** Full 3D view direction including pitch */
        osg::Vec3 viewDirection() const
        {
            float cp = cosf(_pitch);
            return osg::Vec3(cosf(_yaw) * cp, sinf(_yaw) * cp, sinf(_pitch));
        }

        bool consumeFire() { bool b = _fireRequest; _fireRequest = false; return b; }
        bool consumeJump() { bool b = _jumpRequest; _jumpRequest = false; return b; }
        bool isSprinting() const { return _sprint; }
        bool isCaptured() const { return _captured; }

        void applyCamera(osg::Camera* cam, const osg::Vec3& eye)
        {
            cam->setViewMatrixAsLookAt(eye, eye + viewDirection(), osg::Z_AXIS);
        }

    protected:
        void applyKey(int key, bool down)
        {
            int letter = std::tolower(key);
            if (letter == 'w') _keys[0] = down;
            else if (letter == 's') _keys[1] = down;
            else if (letter == 'a') _keys[2] = down;
            else if (letter == 'd') _keys[3] = down;
            else if (key == osgGA::GUIEventAdapter::KEY_Shift_L) _sprint = down;
            else if (down && key == osgGA::GUIEventAdapter::KEY_Space) _jumpRequest = true;
            else if (down && (key == osgGA::GUIEventAdapter::KEY_Control_L ||
                              key == osgGA::GUIEventAdapter::KEY_Control_R))
                _fireRequest = true;
        }

        void resolveWindow(const osgGA::GUIEventAdapter& ea, osgViewer::View* view)
        {
            if (_window.valid()) return;
            osg::GraphicsContext* gc =
                const_cast<osg::GraphicsContext*>(ea.getGraphicsContext());
            if (!gc && view && view->getCamera())
                gc = view->getCamera()->getGraphicsContext();
            osgViewer::GraphicsWindow* gw = dynamic_cast<osgViewer::GraphicsWindow*>(gc);
            if (gw) _window = gw;
        }

        void setCaptured(bool b)
        {
            if (_captured == b || !_window.valid()) return;
            _captured = b;
            osgViewer::GraphicsWindow* gw = _window.get();
            gw->setCursor(b ? osgViewer::GraphicsWindow::NoCursor
                            : osgViewer::GraphicsWindow::InheritCursor);
            if (b) warpToCentre();
        }

        void warpToCentre()
        {
            osgViewer::GraphicsWindow* gw = _window.get();
            if (!gw) return;
            gw->requestWarpPointer(0.5f * gw->getTraits()->width,
                                   0.5f * gw->getTraits()->height);
            _hasLast = false;  // the synthetic move after warping is a new reference
        }

        bool updateMouse(const osgGA::GUIEventAdapter& ea)
        {
            if (!_window.valid()) return false;
            float x = ea.getX(), y = ea.getY();
            if (!_hasLast)
            {
                _lastX = x; _lastY = y; _hasLast = true;
                return true;
            }

            float dx = x - _lastX, dy = y - _lastY;
            _lastX = x; _lastY = y;
            if (fabs(dx) < 500.0f && fabs(dy) < 500.0f)
            {
                _yaw -= dx * _sensitivity;
                _pitch -= dy * _sensitivity;
                if (_pitch > 1.5f) _pitch = 1.5f;
                else if (_pitch < -1.5f) _pitch = -1.5f;
            }

            // Warp only near the window edge: relative deltas stay valid regardless
            // of DPI scaling, and the hidden cursor never leaves the client area
            float halfW = 0.5f * ea.getWindowWidth(), halfH = 0.5f * ea.getWindowHeight();
            bool nearEdge = (halfW > 0.0f && halfH > 0.0f) &&
                (fabs(x - halfW) > 0.8f * halfW || fabs(y - halfH) > 0.8f * halfH);
            if (nearEdge || fabs(ea.getXnormalized()) > 0.85f ||
                fabs(ea.getYnormalized()) > 0.85f)
                warpToCentre();
            return true;
        }

        osg::observer_ptr<osgViewer::GraphicsWindow> _window;
        float _yaw, _pitch, _sensitivity;
        bool _captured, _hasLast;
        float _lastX, _lastY;
        bool _sprint, _fireRequest, _jumpRequest, _keys[4];
    };
}

#endif
