#include <osg/io_utils>
#include <osg/DisplaySettings>
#include <osg/Texture2D>
#include <osg/Viewport>
#include <osgGA/StateSetManipulator>
#include <osgDB/ReadFile>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgViewer/ViewerEventHandlers>
#include <pipeline/Pipeline.h>
#include <pipeline/Utilities.h>
#include <pipeline/Global.h>
#include <ui/ImGui.h>
#include <readerwriter/Utilities.h>
#include <wrappers/Export.h>
#include <algorithm>
#include <cctype>
#include <set>
#include "RacingGame.h"
#include "RacingUI.h"

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
#endif

using namespace racing;

static std::vector<float> buildAutoProfile(const TrackLine& line, float topSpeed)
{
    int n = line.count();
    std::vector<float> v(n, topSpeed);
    // The tire-joint car has ~3.4g of grip; leave margin for braking and steering corrections
    const float mu = 2.1f, down = 0.0003f, g = 9.8f;
    const std::vector<TrackLine::Point>& pts = line.points();
    for (int i = 0; i < n; ++i)
    {
        const osg::Vec3& a = pts[(i - 3 + n) % n].pos;
        const osg::Vec3& b = pts[i].pos;
        const osg::Vec3& c = pts[(i + 3) % n].pos;
        float ab = std::sqrt((b.x() - a.x()) * (b.x() - a.x()) + (b.y() - a.y()) * (b.y() - a.y()));
        float bc = std::sqrt((c.x() - b.x()) * (c.x() - b.x()) + (c.y() - b.y()) * (c.y() - b.y()));
        float ca = std::sqrt((a.x() - c.x()) * (a.x() - c.x()) + (a.y() - c.y()) * (a.y() - c.y()));
        float area = std::fabs((b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x())) * 0.5f;
        float radius = (area > 1e-3f) ? (ab * bc * ca) / (4.0f * area) : 1e6f;
        float k = mu * radius * down;
        float vmax = topSpeed;
        if (radius < 1e5f)
        {
            float v2 = (k < 0.92f) ? (mu * radius * g) / (1.0f - k) : 1e9f;
            vmax = std::min(topSpeed, std::sqrt(std::max(0.0f, v2)));
        }
        v[i] = vmax;
    }
    for (int k = 2 * n - 1; k >= 0; --k)
    {
        int i = k % n, nxt = (i + 1) % n;
        float ds = line.distances()[i + 1] - line.distances()[i];
        v[i] = std::min(v[i], std::sqrt(v[nxt] * v[nxt] + 2.0f * 18.0f * ds));
    }
    return v;
}

/** Lateral offset from the recorded racing line that keeps the car clear of the track walls
    (the racing line itself runs within 2 units of the inner barrier at some corners). */
static std::vector<float> buildAutoOffsets(const TrackLine& line, float clearance = 4.0f)
{
    int n = line.count();
    std::vector<float> raw(n, 0.0f), result(n, 0.0f);
    const std::vector<TrackLine::Point>& pts = line.points();
    for (int i = 0; i < n; ++i)
    {
        float left = pts[i].left, right = pts[i].right;
        if (left >= clearance && right >= clearance) continue;
        if (left < right)  // too close to the left wall: move right (+lateral)
            raw[i] = std::min(clearance - left, 0.5f * (right - left));
        else
            raw[i] = -std::min(clearance - right, 0.5f * (left - right));
    }
    // Smooth so the target line does not zig-zag between neighbouring points
    for (int i = 0; i < n; ++i)
    {
        float sum = 0.0f; int count = 0;
        for (int k = -3; k <= 3; ++k)
        {
            sum += raw[(i + k + n) % n]; ++count;
        }
        result[i] = sum / (float)count;
    }
    return result;
}

/** Signed curvature (+left) of the clearance-offset line, in 1/world-unit. */
static std::vector<float> buildAutoCurvature(const TrackLine& line, const std::vector<float>& offsets)
{
    int n = line.count();
    std::vector<float> k(n, 0.0f), result(n, 0.0f);
    const float pi = 3.14159265358979323846f;
    for (int i = 0; i < n; ++i)
    {
        int ip = (i - 2 + n) % n, in = (i + 2) % n;
        osg::Vec3 p0 = line.sample(line.distances()[ip], offsets[ip]).pos;
        osg::Vec3 p1 = line.sample(line.distances()[i], offsets[i]).pos;
        osg::Vec3 p2 = line.sample(line.distances()[in], offsets[in]).pos;
        osg::Vec2 v1(p1.x() - p0.x(), p1.y() - p0.y()), v2(p2.x() - p1.x(), p2.y() - p1.y());
        float len = 0.5f * (v1.length() + v2.length());
        if (len < 1e-3f) continue;
        float a1 = std::atan2(v1.y(), v1.x()), a2 = std::atan2(v2.y(), v2.x());
        float d = a2 - a1;
        while (d > pi) d -= 2.0f * pi;
        while (d < -pi) d += 2.0f * pi;
        k[i] = d / len;
    }
    for (int i = 0; i < n; ++i)
    {
        float sum = 0.0f;
        for (int j = -3; j <= 3; ++j) sum += k[(i + j + n) % n];
        result[i] = sum / 7.0f;
    }
    return result;
}

class GameKeyHandler : public osgGA::GUIEventHandler
{
public:
    GameKeyHandler(RacingGame* g) : _game(g) {}

    bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&) override
    {
        if (!_game) return false;
        switch (ea.getEventType())
        {
        case osgGA::GUIEventAdapter::KEYDOWN:
            {
                int key = normalizeKey(ea.getKey());
                _keys.insert(key);
                bool imguiCapture = ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard;
                ScreenState st = _game->state();
                if (key == osgGA::GUIEventAdapter::KEY_Escape)
                {
                    if (_game->showHelp()) _game->setShowHelp(false);
                    else if (st == SCREEN_RACE) _game->togglePause();
                    return true;
                }
                if (imguiCapture && st != SCREEN_RACE) return false;
                if (st == SCREEN_RACE)
                {
                    if (key == 'c') _game->cycleCamera();
                    else if (key == 't') _game->resetToTrack();
                    else if (key == 'r') _game->restartCurrent();
                    else if (key == 'p') _game->togglePause();
                }
                else if (st == SCREEN_RESULT && !imguiCapture)
                {
                    if (key == 'r' || key == osgGA::GUIEventAdapter::KEY_Return) { /* handled by UI button; optional */ }
                }
                updateInput();
                return true;
            }
        case osgGA::GUIEventAdapter::KEYUP:
            {
                int key = normalizeKey(ea.getKey());
                _keys.erase(key); updateInput(); return true;
            }
        default: break;
        }
        return false;
    }

    void clear() { _keys.clear(); updateInput(); }

protected:
    static int normalizeKey(int k)
    {
        if (k >= 'A' && k <= 'Z') return k - 'A' + 'a';
        return k;
    }
    bool down(int k) const { return _keys.find(k) != _keys.end(); }
    void updateInput()
    {
        RaceInput in;
        in.throttle = down('w') || down(osgGA::GUIEventAdapter::KEY_Up);
        in.brake = down('s') || down(osgGA::GUIEventAdapter::KEY_Down);
        in.steerLeft = down('a') || down(osgGA::GUIEventAdapter::KEY_Left);
        in.steerRight = down('d') || down(osgGA::GUIEventAdapter::KEY_Right);
        in.ers = down('e') || down(osgGA::GUIEventAdapter::KEY_Shift_L) || down(osgGA::GUIEventAdapter::KEY_Shift_R);
        in.handbrake = down(osgGA::GUIEventAdapter::KEY_Space);
        _game->handleInput(in);
    }
    RacingGame* _game;
    std::set<int> _keys;
};

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);

    std::string assetArg; arguments.read("--assets", assetArg);
    std::string gotoState; arguments.read("--goto", gotoState);
    int vehicleArg = -1; arguments.read("--vehicle", vehicleArg);
    std::string vehicleName; arguments.read("--car", vehicleName);
    bool autoThrottle = arguments.read("--auto-throttle");
    bool noQuali = arguments.read("--no-quali");
    bool skipLights = arguments.read("--skip-lights");
    int lapsArg = 0; arguments.read("--laps", lapsArg);
    int levelArg = -1; arguments.read("--level", levelArg);

    std::string assetDir = RacingGame::findAssetDir(assetArg);
    OSG_NOTICE << "[GameRacing] asset directory: " << assetDir << std::endl;

    RacingGame game;
    game.setAssetDir(assetDir);
    if (vehicleArg >= 0) game.setSelectedVehicle(vehicleArg);
    if (!vehicleName.empty())
    {
        const std::vector<VehicleSpec>& specs = getVehicleSpecs();
        for (size_t i = 0; i < specs.size(); ++i) if (specs[i].id == vehicleName) game.setSelectedVehicle((int)i);
    }
    if (noQuali) game.options().quali = false;
    if (lapsArg == 1 || lapsArg == 3 || lapsArg == 5) game.options().laps = lapsArg;
    if (levelArg >= 0 && levelArg <= 2) game.options().level = levelArg;

    // Sky/IBL: barcelona.hdr + ibl.rseq gives known-good PBR ambient; the visible sky uses the
    // game's own skybox.glb texture when it can be loaded.
    osg::ref_ptr<osg::Texture2D> gameSky = game.loadGameSkyboxTexture();
    osgVerse::StandardPipelineParameters spp(SHADER_DIR, SKYBOX_DIR + "barcelona.hdr");
    if (gameSky.valid())
    {
        spp.skyboxMap = gameSky;
        OSG_NOTICE << "[GameRacing] Using game skybox texture for visible sky\n";
    }
    spp.enablePostEffects = true; spp.enableAO = true; spp.enableGI = false;
    spp.enableBloom = true; spp.enableExposure = false;
    spp.shadowNumber = 2; spp.shadowResolution = 2048;
    spp.shadowMaxDistance = 140.0;
    spp.enable3DGS = false;
    spp.enableVSync = true;

    osg::ref_ptr<osgVerse::StandardPipelineViewer> viewer = new osgVerse::StandardPipelineViewer(spp, true, false);
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    viewer->getCamera()->setClearColor(osg::Vec4(0.52f, 0.70f, 0.88f, 1.0f));
    viewer->getCamera()->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    viewer->getCamera()->setAllowEventFocus(true);
    viewer->setSceneData(game.getSceneRoot());

    // HUD camera for ImGui (POST_RENDER after sky/post pipeline cameras)
    osg::ref_ptr<osg::Camera> hudCam = new osg::Camera;
    hudCam->setName("GameRacingHud");
    hudCam->setClearMask(GL_DEPTH_BUFFER_BIT);
    hudCam->setRenderOrder(osg::Camera::POST_RENDER, 30000);
    hudCam->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    hudCam->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
    hudCam->setViewMatrix(osg::Matrix::identity());
    hudCam->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1920.0, 0.0, 1080.0));
    hudCam->setAllowEventFocus(false);
    hudCam->setNodeMask(0xFFFFFFFF);
    osgVerse::Pipeline::setPipelineMask(*hudCam, FORWARD_SCENE_MASK);
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
    hudCam->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
#endif
    game.getSceneRoot()->addChild(hudCam.get());

    osg::ref_ptr<RacingUI> ui = new RacingUI(&game);
    osg::ref_ptr<osgVerse::ImGuiManager> imgui = new osgVerse::ImGuiManager;
    std::string fontPath;
    const char* fontCandidates[] = { "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/arialbd.ttf",
                                     "C:/Windows/Fonts/LXGWFasmartGothic.otf" };
    for (int i = 0; i < 3; ++i) if (osgDB::fileExists(fontCandidates[i])) { fontPath = fontCandidates[i]; break; }
    if (!fontPath.empty()) imgui->setChineseSimplifiedFont(fontPath);
    imgui->initialize(ui.get());
    imgui->addToView(viewer.get(), hudCam.get());

    osg::ref_ptr<GameKeyHandler> keyHandler = new GameKeyHandler(&game);
    viewer->addEventHandler(keyHandler.get());
    viewer->addEventHandler(new osgViewer::StatsHandler);
    viewer->addEventHandler(new osgViewer::WindowSizeHandler);

    viewer->setUpViewOnSingleScreen(0);
    viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    bool agentMode = osgVerse::configureViewerForAgent(arguments, viewer.get());
    viewer->realize();

    // Automation / verification transitions
    bool autoTransitioned = false;
    double lastT = 0.0;
    std::vector<float> autoProfile, autoOffsets, autoCurvature;
    while (!viewer->done() && !game.quitRequested())
    {
        double t = viewer->getFrameStamp() ? viewer->getFrameStamp()->getSimulationTime() : 0.0;
        double dt = (lastT > 0.0) ? (t - lastT) : 0.016; lastT = t;
        dt = std::max(0.001, std::min(0.05, dt));

        if (game.isLoading())
        {
            game.update(dt);
            if (game.isLoading()) game.loadNextStep();
            if (!game.isLoading())
            {
                // optional direct navigation for automated capture
                if (gotoState == "garage") game.enterGarage();
                else if (gotoState == "race")
                {
                    if (noQuali) game.options().quali = false;
                    game.enterGarage(); game.startEvent();
                    if (skipLights) game.debugSkipLights();
                }
            }
        }
        else
        {
            if (!autoTransitioned && gotoState == "race" && game.state() == SCREEN_RACE)
                autoTransitioned = true;
            if (autoThrottle && game.state() == SCREEN_RACE && !game.paused())
            {
                RaceInput in = RaceInput();
                if (game.lightsOut())
                {
                    TrackLine& line = getTrackLine();
                    if (autoProfile.empty()) autoProfile = buildAutoProfile(line, 155.0f);
                    if (autoOffsets.empty()) autoOffsets = buildAutoOffsets(line);
                    if (autoCurvature.empty()) autoCurvature = buildAutoCurvature(line, autoOffsets);
                    osg::Vec3 pos = game.playerWorldPosition();
                    TrackLine::Location loc = line.locate(pos.x(), pos.y());
                    float speedNow = std::max(0.0f, game.playerSpeed());
                    int curIdx = line.indexAt(line.wrap(loc.s));
                    const float kPi = 3.14159265358979323846;
                    auto wrapAngle = [kPi](float a)
                    {
                        while (a > (float)kPi) a -= (float)(2.0 * kPi);
                        while (a < -(float)kPi) a += (float)(2.0 * kPi);
                        return a;
                    };

                    // Curvature feed-forward plus heading/lateral feedback relative to the
                    // clearance-offset line: follows the line closely without corner cutting
                    float off0 = (curIdx >= 0 && curIdx < (int)autoOffsets.size()) ? autoOffsets[curIdx] : 0.0f;
                    float ds = 6.0f;
                    int aheadIdx = line.indexAt(line.wrap(loc.s + ds));
                    float offA = (aheadIdx >= 0 && aheadIdx < (int)autoOffsets.size()) ? autoOffsets[aheadIdx] : 0.0f;
                    TrackPose curPose = line.sample(loc.s, off0);
                    TrackPose aheadPose = line.sample(loc.s + ds, offA);
                    float tdx = aheadPose.pos.x() - curPose.pos.x(), tdy = aheadPose.pos.y() - curPose.pos.y();
                    float tlen = std::sqrt(tdx * tdx + tdy * tdy);
                    if (tlen < 1e-4f) { tdx = std::cos(curPose.heading); tdy = std::sin(curPose.heading); tlen = 1.0f; }
                    tdx /= tlen; tdy /= tlen;
                    float pathHeading = std::atan2(tdy, tdx);
                    float ePsi = wrapAngle(pathHeading - game.playerHeading());
                    float rx = tdy, ry = -tdx;
                    float eLat = (pos.x() - curPose.pos.x()) * rx + (pos.y() - curPose.pos.y()) * ry;
                    float ld = 18.0f + 0.65f * speedNow;
                    float kPsi = 2.0f / ld, kLat = 2.0f / (ld * ld);
                    float ffCurv = (curIdx >= 0 && curIdx < (int)autoCurvature.size()) ? autoCurvature[curIdx] : 0.0f;
                    float kappa = ffCurv + kPsi * ePsi + kLat * eLat;
                    float wheelbase = 5.1f, maxSteerAngle = 0.52f;
                    float aLatMax = 3.2f * (9.8f + 0.0003f * speedNow * speedNow);
                    float steerLimit = maxSteerAngle;
                    if (speedNow * speedNow > 1.0f &&
                        speedNow * speedNow * std::tan(maxSteerAngle) > wheelbase * aLatMax)
                        steerLimit = std::atan(wheelbase * aLatMax / (speedNow * speedNow));
                    float steerDes = std::atan(wheelbase * kappa);
                    in.steer = std::max(-1.0f, std::min(1.0f, -steerDes / steerLimit));
                    float err = ePsi;

                    // speed control: brake early enough for upcoming corners
                    float target = line.length();
                    int idx = line.indexAt(line.wrap(loc.s));
                    if (idx >= 0 && idx < (int)autoProfile.size()) target = autoProfile[idx];
                    const float decel = 18.0f;
                    for (int k = 1; k <= 32; ++k)
                    {
                        float ds = (float)k * 8.0f;
                        int pi = line.indexAt(line.wrap(loc.s + ds));
                        if (pi < 0 || pi >= (int)autoProfile.size()) continue;
                        float vp = autoProfile[pi] * 0.96f;
                        float allowed = std::sqrt(vp * vp + 2.0f * decel * ds);
                        target = std::min(target, allowed);
                    }
                    if (std::fabs(err) > 0.35f && game.playerSpeed() > 40.0f)
                        target = std::min(target, std::max(15.0f, game.playerSpeed() * 0.75f));
                    in.throttle = game.playerSpeed() < target - 1.0f;
                    in.brake = game.playerSpeed() > target + 2.0f;
                    in.ers = in.throttle && game.playerSpeed() > 80.0f;
                }
                game.handleInput(in);
            }
            game.update(dt);
        }

        // Update camera and HUD viewport
        int w = 1280, h = 720;
        if (viewer->getCamera() && viewer->getCamera()->getViewport())
        { w = (int)viewer->getCamera()->getViewport()->width(); h = (int)viewer->getCamera()->getViewport()->height(); }
        game.updateCamera(dt, viewer->getCamera(), w, h);
        if (viewer->getCamera() && viewer->getCamera()->getViewport())
            hudCam->setViewport(new osg::Viewport(*viewer->getCamera()->getViewport()));
        viewer->frame();
    }
    return osgVerse::getAgentExitCode();
}
