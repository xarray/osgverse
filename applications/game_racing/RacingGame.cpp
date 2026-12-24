#include <osg/io_utils>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/ComputeBoundsVisitor>
#include <osg/NodeVisitor>
#include <osg/StateSet>
#include <osg/Material>
#include <osg/Texture2D>
#include <osgDB/ReadFile>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgDB/Options>
#include <animation/PhysicsEngine.h>
#include <pipeline/Global.h>
#include <pipeline/Pipeline.h>
#include <pipeline/Utilities.h>
#include <modeling/Utilities.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <iomanip>
#include "RacingGame.h"
using namespace osgVerse;

namespace racing
{
    // Vehicle geometry/physics constants (world units: 1 unit = 0.6 meters of displayed km/h scale)
    static const float kChassisHalfL = 2.7f;
    static const float kChassisHalfW = 1.5f;
    static const float kChassisHalfH = 0.35f;
    static const float kWheelRadius = 0.80f;
    static const float kAxleFrontX = 2.55f;
    static const float kAxleRearX = -2.55f;
    static const float kTrackHalfY = 1.70f;
    static const float kChassisCenterZ = 1.15f;
    static const float kChassisMass = 800.0f;
    static const float kWheelHalfWidth = 0.22f;
    static const float kWheelMountZ = 0.0f;
    static const float kSuspensionRestLength = 0.42f;
    static const float kSuspensionTravel = 0.55f;
    static const float kTireForceHeight = 0.50f;
    static const float kBaseLateralFriction = 3.4f;
    static const float kBaseRollingFriction = 3.8f;
    static const float kGridGap = 16.0f;
    static const osg::Vec2 kStartPosition(1908.6024632831025f, -1844.1873402258923f);

    static std::string toLowerStr(std::string s)
    { for (size_t i = 0; i < s.size(); ++i) s[i] = (char)std::tolower((unsigned char)s[i]); return s; }

    /** Collects the rendered scene geometry used as static obstacle collision (walls, barriers,
        fences, buildings, trees, kerbs/rubble and the grass/hill terrain), while leaving the road
        surface out: wheels run on the smooth collision ribbon built along the racing line so road
        mesh triangles and seams do not kick the suspension. */
    struct ObstacleMeshCollector : public osgVerse::MeshCollector
    {
        static bool isRoadMaterial(const std::string& name)
        {
            std::string n = toLowerStr(name);
            return n.find("road") != std::string::npos || n.find("rmbl") != std::string::npos;
        }

        virtual void apply(osg::Geometry& geom)
        {
            osg::StateSet* ss = geom.getStateSet();
            std::string name;
            if (ss)
            {
                osg::Material* mtl = dynamic_cast<osg::Material*>(
                    ss->getAttribute(osg::StateAttribute::MATERIAL));
                if (mtl) name = mtl->getName();
                if (name.empty()) name = ss->getName();
                if (name.empty())
                {
                    osg::Texture* tex = dynamic_cast<osg::Texture*>(
                        ss->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
                    if (tex) name = tex->getName();
                }
            }
            if (isRoadMaterial(name)) return;
            osgVerse::MeshCollector::apply(geom);
        }
    };

    static double nowSeconds()
    {
        return (double)osg::Timer::instance()->time_s();
    }

    const std::vector<VehicleSpec>& getVehicleSpecs()
    {
        static bool inited = false;
        static std::vector<VehicleSpec> specs;
        if (!inited)
        {
            inited = true;
            VehicleSpec v;
            v.id = "kysman"; v.displayName = "Basic"; v.modelFile = "cars/kysman.glb"; v.aiModelFile = "cars/ai-kysman.glb";
            v.cornering = 28; v.topSpeedKmh = 285; v.accelMultiplier = 0.82f;
            v.raceCornering = 54; v.raceTopKmh = 316; v.raceAccelMultiplier = 1.06f;
            v.traitName = "Bruiser"; v.traitText = "Pushes rivals aside and barely slows down in contact";
            v.shove = 3.5f; v.hold = 0.25f; v.bump = true; v.drain = 1.0f; v.refill = 1.0f; v.tow = 1.5f;
            v.color.set(0.78f, 0.80f, 0.85f, 1.0f); specs.push_back(v);

            v.id = "tcrWhite"; v.displayName = "Standard White"; v.modelFile = "cars/tcrWhite.glb"; v.aiModelFile = "cars/ai-white.glb";
            v.cornering = 38; v.topSpeedKmh = 278; v.accelMultiplier = 0.72f;
            v.raceCornering = 60; v.raceTopKmh = 312; v.raceAccelMultiplier = 1.0f;
            v.traitName = "Big battery"; v.traitText = "ERS lasts twice as long and recharges twice as fast";
            v.shove = 1; v.hold = 1; v.bump = false; v.drain = 0.5f; v.refill = 2.0f; v.tow = 1.0f;
            v.color.set(0.95f, 0.95f, 0.97f, 1.0f); specs.push_back(v);

            v.id = "redBlack"; v.displayName = "Glossy Red"; v.modelFile = "cars/redBlack.glb"; v.aiModelFile = "cars/ai-red.glb";
            v.cornering = 45; v.topSpeedKmh = 345; v.accelMultiplier = 0.95f;
            v.raceCornering = 45; v.raceTopKmh = 345; v.raceAccelMultiplier = 0.95f;
            v.traitName = "Top speed"; v.traitText = "The fastest car on the straights";
            v.shove = 1; v.hold = 1; v.bump = false; v.drain = 1; v.refill = 1; v.tow = 1;
            v.color.set(0.95f, 0.16f, 0.12f, 1.0f); specs.push_back(v);

            v.id = "white"; v.displayName = "Solid White"; v.modelFile = "cars/white.glb"; v.aiModelFile = "cars/ai-white.glb";
            v.cornering = 85; v.topSpeedKmh = 312; v.accelMultiplier = 1.02f;
            v.raceCornering = 85; v.raceTopKmh = 312; v.raceAccelMultiplier = 1.02f;
            v.traitName = "Downforce"; v.traitText = "Carries the most speed through corners";
            v.shove = 1; v.hold = 1; v.bump = false; v.drain = 1; v.refill = 1; v.tow = 1;
            v.color.set(0.98f, 0.98f, 1.0f, 1.0f); specs.push_back(v);

            v.id = "green"; v.displayName = "Neon Green"; v.modelFile = "cars/green.glb"; v.aiModelFile = "cars/ai-green.glb";
            v.cornering = 50; v.topSpeedKmh = 322; v.accelMultiplier = 1.28f;
            v.raceCornering = 50; v.raceTopKmh = 322; v.raceAccelMultiplier = 1.28f;
            v.traitName = "Launch"; v.traitText = "The quickest off the line and out of corners";
            v.shove = 1; v.hold = 1; v.bump = false; v.drain = 1; v.refill = 1; v.tow = 1;
            v.color.set(0.62f, 1.0f, 0.30f, 1.0f); specs.push_back(v);
        }
        return specs;
    }

    struct RacingGame::VehiclePhysics
    {
        struct Wheel
        {
            osg::Vec3 mount; bool front, grounded, hasJoint;
            std::string jointName, groundName; float builtGrip;
            Wheel() : front(false), grounded(false), hasJoint(false), builtGrip(-1.0f) {}
        };
        PhysicsEngine* engine;
        RigidBodyBase* chassisBody;
        Wheel wheels[4];
        float steeringCurrent;
        VehiclePhysics() : engine(NULL), chassisBody(NULL), steeringCurrent(0.0f) {}

        /** Frame B of a tire joint in chassis local space: x-axis is the suspension axis (up into
            the chassis), z-axis is the wheel axle (left), y-axis is forward; steering rotates it
            around the up axis. The translation is the wheel mount (top of the suspension). */
        static osg::Matrix makeWheelFrame(const osg::Vec3& mount, float steerAngle)
        {
            osg::Matrix base(0.0f, 0.0f, 1.0f, 0.0f,
                             1.0f, 0.0f, 0.0f, 0.0f,
                             0.0f, 1.0f, 0.0f, 0.0f,
                             0.0f, 0.0f, 0.0f, 1.0f);
            return base * osg::Matrix::rotate(steerAngle, osg::Z_AXIS) * osg::Matrix::translate(mount);
        }

        PhysicsEngine::TireJointSetting makeTireSetting(float grip, float brakeForce) const
        {
            PhysicsEngine::TireJointSetting ts;
            ts.radius = kWheelRadius; ts.halfWidth = kWheelHalfWidth;
            ts.maxSuspensionLength = kSuspensionTravel; ts.restLength = kSuspensionRestLength;
            ts.suspensionHertz = 2.5f; ts.suspensionDampingRatio = 0.9f; ts.bumpDampingRatio = 0.25f;
            ts.maxSuspensionForce = 6.0f * kChassisMass * 9.8f;
            ts.bumpStopHertz = 6.0f; ts.bumpStopDampingRatio = 1.0f;
            ts.lateralFriction = kBaseLateralFriction * grip;
            ts.rollingFriction = kBaseRollingFriction * grip;
            ts.rollingResistance = 0.03f;
            ts.brakeForce = brakeForce;
            ts.tireForceHeight = kTireForceHeight;
            return ts;
        }

        void create(PhysicsEngine* pe, const osg::Matrix& start, float halfLength)
        {
            engine = pe; chassisBody = NULL; steeringCurrent = 0.0f;
            PhysicsEngine::BodySetting bs;
            bs.allowSleep = false; bs.linearDamping = 0.02f; bs.angularDamping = 0.25f;
            chassisBody = pe->createBody("chassis", bs, start);
            PhysicsEngine::ShapeSetting csChassis; csChassis.friction = 0.2f; csChassis.restitution = 0.0f;
            pe->addShapeToBody(chassisBody, pe->createPhysicsBox(osg::Vec3(halfLength, kChassisHalfW, kChassisHalfH)),
                               kChassisMass, &csChassis);
            // Lower the center of mass for stability; combined with tireForceHeight it keeps the car
            // from rolling over under high lateral / braking loads
            pe->setMassCenter("chassis", osg::Vec3(0.0f, 0.0f, -0.28f));

            static const float wheelX[4] = { kAxleFrontX, kAxleFrontX, kAxleRearX, kAxleRearX };
            static const float wheelY[4] = { kTrackHalfY, -kTrackHalfY, kTrackHalfY, -kTrackHalfY };
            static const bool front[4] = { true, true, false, false };
            for (int i = 0; i < 4; ++i)
            {
                Wheel& w = wheels[i];
                w.front = front[i]; w.grounded = false; w.hasJoint = false; w.builtGrip = -1.0f;
                w.groundName.clear(); w.jointName = "tire" + std::to_string(i);
                w.mount.set(wheelX[i], wheelY[i], kWheelMountZ);
            }
        }

        osg::Matrix transform() const
        { bool ok = false; return engine ? engine->getTransform("chassis", ok) : osg::Matrix(); }

        osg::Vec3 velocity() const
        { return engine ? engine->getVelocity("chassis", true) : osg::Vec3(); }

        osg::Vec3 forward() const
        {
            osg::Vec3 f = transform().getRotate() * osg::Vec3(1.0f, 0.0f, 0.0f);
            f.z() = 0.0f; if (f.length2() < 1e-6f) f.set(1.0f, 0.0f, 0.0f);
            f.normalize(); return f;
        }

        float signedSpeed() const
        {
            osg::Vec3 v = velocity(); v.z() = 0.0f;
            return v * forward();
        }

        /** Update wheel casts and tire joints for the current chassis pose. The tire joints solve
            suspension and tire forces themselves during PhysicsEngine::advance(). */
        int updateWheels(float grip, float brakeForce, const osg::Matrix& cm, const osg::Vec3& up)
        {
            PhysicsEngine::QueryFilter filter; filter.excludeNames.insert("chassis");
            const float lift = 0.5f * kWheelRadius;
            const float travel = lift + kWheelRadius + kSuspensionTravel + 0.15f;
            int groundedCount = 0;
            for (int i = 0; i < 4; ++i)
            {
                Wheel& w = wheels[i];
                osg::Vec3 mountWorld = w.mount * cm;
                osg::Vec3 origin = mountWorld + up * lift;
                PhysicsEngine::RaycastHit hit;
                bool hitOk = engine->raycast(origin, origin - up * travel, hit, filter, true);
                osg::Vec3 n = hit.normal; if (n.normalize() < 1e-5f) n = up;
                if (n * up < 0.0f) n = -n;  // tolerate either winding of the track mesh
                if (hitOk && n * up > 0.25f)  // reject walls and faces steeper than ~75 degrees
                {
                    w.grounded = true; groundedCount++;
                    std::string gName = hit.name.empty() ? "ground" : hit.name;
                    RigidBodyBase* groundBody = engine->getRigidBody(gName);
                    if (!groundBody) groundBody = engine->getRigidBody("ground");
                    bool needRebuild = !w.hasJoint || w.groundName != gName ||
                                       std::fabs(w.builtGrip - grip) > 0.015f;
                    if (needRebuild)
                    {
                        PhysicsEngine::TireJointSetting ts = makeTireSetting(grip, brakeForce);
                        if (w.hasJoint)
                        {
                            engine->getTireJointImpulses(w.jointName, ts.suspensionImpulse, ts.stopImpulse,
                                                         ts.lateralImpulse, ts.rollingImpulse);
                            engine->removeConstraint(w.jointName); w.hasJoint = false;
                        }
                        osg::Matrix fb = makeWheelFrame(w.mount, w.front ? steeringCurrent : 0.0f);
                        ConstraintBase* c = engine->createTireJoint(
                            groundBody, hit.position, n, chassisBody, fb, ts);
                        if (c) { engine->addConstraint(w.jointName, c, false); w.hasJoint = true; }
                        w.groundName = gName; w.builtGrip = grip;
                    }
                    else
                    {
                        engine->updateTireJointContact(w.jointName, hit.position, n);
                        if (w.front)
                            engine->setTireJointFrame(w.jointName,
                                makeWheelFrame(w.mount, steeringCurrent));
                        engine->setTireJointBrakeForce(w.jointName, brakeForce);
                    }
                }
                else
                {
                    w.grounded = false;
                    if (w.hasJoint) { engine->removeConstraint(w.jointName); w.hasJoint = false; }
                }
            }
            return groundedCount;
        }

        void applyInput(float throttle, float brake, float steer, float dt, float maxSpeed,
                        float accelMult, float grip, bool ersBoost, bool offTrack, bool frozen)
        {
            if (!engine || !chassisBody) return;
            osg::Vec3 center = engine->getCenterOfMass("chassis");
            osg::Matrix cm = transform();
            osg::Vec3 fwd = forward();
            osg::Vec3 vel = velocity();
            osg::Vec3 horizVel(vel.x(), vel.y(), 0.0f);
            float speed = horizVel * fwd;
            float absSpeed = std::fabs(speed);
            osg::Vec3 up = cm.getRotate() * osg::Vec3(0.0f, 0.0f, 1.0f); up.normalize();

            // Steering angle: limit it at speed so the front tires stay inside the grip circle
            const float maxSteerAngle = 0.52f;
            const float wheelbase = kAxleFrontX - kAxleRearX;
            float speed2 = speed * speed;
            float lateralLimit = kBaseLateralFriction * std::max(0.3f, grip) * (9.8f + 0.0003f * speed2);
            float steerLimit = maxSteerAngle;
            if (speed2 > 1.0f && speed2 * std::tan(maxSteerAngle) > wheelbase * lateralLimit)
                steerLimit = std::atan(wheelbase * lateralLimit / speed2);
            float targetSteer = -steer * steerLimit;
            float maxTurn = 4.5f * dt;
            steeringCurrent += std::max(-maxTurn, std::min(maxTurn, targetSteer - steeringCurrent));
            if (std::fabs(steeringCurrent) < 1e-4f) steeringCurrent = 0.0f;

            float brakeForce = 0.0f; bool reversing = false;
            if (!frozen && brake > 0.02f)
            {
                if (speed > 0.5f)
                {
                    float decel = 42.0f * brake * std::max(0.5f, grip);
                    brakeForce = kChassisMass * decel / 4.0f;
                }
                else reversing = true;
            }

            int groundedCount = updateWheels(grip, brakeForce, cm, up);
            if (frozen)
            {
                // Hold the car on the grid while waiting for the lights
                engine->setVelocity("chassis", osg::Vec3(0.0f, 0.0f, 0.0f), true);
                engine->setVelocity("chassis", osg::Vec3(0.0f, 0.0f, 0.0f), false);
                return;
            }

            // Engine / reverse forces are applied to the chassis; the tire joints convert them
            // into traction through their rolling friction constraints
            if (groundedCount > 0)
            {
                if (throttle > 0.02f && speed >= -0.5f)
                {
                    if (speed < maxSpeed)
                    {
                        float boost = ersBoost ? 1.30f : 1.0f;
                        float accelRate = 33.0f * accelMult * grip * boost *
                                          std::pow(std::max(0.04f, 1.0f - std::max(0.0f, speed) /
                                                            std::max(1.0f, maxSpeed)), 0.48f);
                        engine->applyImpulse("chassis", center,
                                             fwd * (kChassisMass * accelRate * dt), true, true);
                    }
                }
                else if (reversing && speed > -30.0f)
                {
                    engine->applyImpulse("chassis", center,
                                         -fwd * (kChassisMass * 14.0f * dt), true, true);
                }
            }

            // Aerodynamic drag / off-track drag
            float dragCoef = offTrack ? 0.0022f : 0.00022f;
            if (absSpeed > 1.0f)
            {
                float decel = dragCoef * absSpeed * absSpeed;
                osg::Vec3 dir = horizVel; dir.normalize();
                engine->applyImpulse("chassis", center,
                                     -dir * (kChassisMass * std::min(decel, 40.0f) * dt), true, true);
            }
            // Downforce: adds vertical load and keeps the suspension settled
            if (absSpeed > 5.0f)
            {
                float down = 0.0003f * absSpeed * absSpeed;
                engine->applyImpulse("chassis", center,
                                     osg::Vec3(0.0f, 0.0f, -kChassisMass * down * dt), true, true);
            }
        }
    };

    static osg::Matrix makeChassisMatrix(const TrackPose& pose, float height)
    {
        osg::Matrix r; r.makeRotate(pose.heading, osg::Z_AXIS);
        return r * osg::Matrix::translate(pose.pos.x(), pose.pos.y(), pose.pos.z() + height);
    }

    static osg::Vec3 trackSurfaceNormal(const TrackPose& pose)
    {
        osg::Vec3 f(std::cos(pose.heading), std::sin(pose.heading), pose.slope);
        osg::Vec3 right(std::sin(pose.heading), -std::cos(pose.heading), 0.0f);
        osg::Vec3 up = right ^ f;  // right x forward = up? check sign below
        if (up.z() < 0.0f) up = -up;
        up.normalize(); return up;
    }

    static osg::Matrix makeCarPoseMatrix(const TrackPose& pose, float centerHeight)
    {
        osg::Vec3 forward(std::cos(pose.heading), std::sin(pose.heading), pose.slope);
        forward.normalize();
        osg::Vec3 right(std::sin(pose.heading), -std::cos(pose.heading), 0.0f);
        osg::Vec3 up = right ^ forward; if (up.z() < 0.0f) up = -up; up.normalize();
        osg::Vec3 f = up ^ right; f.normalize(); // orthogonal forward
        osg::Vec3 left = -right;
        osg::Vec3 pos = pose.pos + up * centerHeight;
        osg::Matrix m;
        m(0,0)=f.x(); m(0,1)=f.y(); m(0,2)=f.z(); m(0,3)=0.0f;
        m(1,0)=left.x(); m(1,1)=left.y(); m(1,2)=left.z(); m(1,3)=0.0f;
        m(2,0)=up.x(); m(2,1)=up.y(); m(2,2)=up.z(); m(2,3)=0.0f;
        m(3,0)=pos.x(); m(3,1)=pos.y(); m(3,2)=pos.z(); m(3,3)=1.0f;
        return m;
    }

    RacingGame::RacingGame()
    :   _loadProgress(0.0f), _loadStep(0), _state(SCREEN_LOADING), _resultType(RESULT_RACE),
        _selectedVehicle(0), _nickname("PLAYER"), _paused(false), _showHelp(false),
        _quitRequested(false), _frameTime(0.0), _totalSteps(12),
        _playerHeading(0.0f), _playerProgress(0.0f), _playerSpeed(0.0f), _playerSteer(0.0f),
        _playerThrottle(0.0f), _playerBrake(0.0f), _playerPosition(1), _gear(1),
        _ersCharge(0.85f), _ersBoost(false), _tyreWear(0.0f), _cameraMode(0),
        _playerLateralSide_(0), _wrongWayTime(0.0f), _wrongWay(false), _offTrack(false),
        _driftTimer(0.0), _menuTime(0.0f), _menuShot(-1), _garageAngle(2.5f),
        _qualifying(false), _raceFinished(false), _raceClock(0.0), _sessionTime(0.0),
        _totalSessionTime(0.0), _lightsTime(0.0), _lightsStep(0), _lightsActive(false),
        _lightsOut(false), _lightsOutRung(false), _simAccumulator(0.0), _reactionTimer(0.0),
        _lastWrongWayToast(-10.0), _raceStartTime(0.0), _toastStyle(0), _camFov(62.0f),
        _camInitialized(false), _playerLapStartS(0.0f), _playerLastProgress(0.0f),
        _hasCarState(false), _interpAlpha(0.0f)
    {
        _sceneRoot = new osg::Group; _sceneRoot->setName("GameRacingRoot");
        // Render the world through the deferred G-buffer (PBR, shadows and alpha cut-out);
        // nodes without a pipeline mask are treated as forward-only by the pipeline
        Pipeline::setPipelineMask(*_sceneRoot, DEFERRED_SCENE_MASK | SHADOW_CASTER_MASK);
        _playerMount = new osg::MatrixTransform; _playerMount->setName("PlayerCarMount");
        _playerMount->setNodeMask(0);
        _sceneRoot->addChild(_playerMount.get());
        _loadText = "Loading the circuit...";
        _lightsAt[0] = 1.4; for (int i = 1; i < 6; ++i) _lightsAt[i] = _lightsAt[i - 1] + 0.9;
    }

    RacingGame::~RacingGame()
    {
        _vehicle.reset();
        _physics = NULL;
    }

    std::string RacingGame::findAssetDir(const std::string& argDir)
    {
        std::vector<std::string> candidates;
        if (!argDir.empty()) candidates.push_back(argDir);
        candidates.push_back(BASE_DIR + "/models/GameRacing");
        candidates.push_back("../models/GameRacing");
        candidates.push_back("../../assets/models/GameRacing");
        candidates.push_back("../assets/models/GameRacing");
#ifdef RACING_ASSET_DIR
        candidates.push_back(RACING_ASSET_DIR);
#endif
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            std::string p = osgDB::convertFileNameToNativeStyle(candidates[i]);
            if (!p.empty() && p[p.size() - 1] != '/' && p[p.size() - 1] != '\\') p += "/";
            if (osgDB::fileExists(p + "track/scene.glb")) return p;
        }
        return "models/GameRacing/";
    }

    osg::Texture2D* RacingGame::loadGameSkyboxTexture()
    {
        if (_skyboxTexture.valid()) return _skyboxTexture.get();
        std::string file = _assetDir + "sky/skybox.glb";
        if (!osgDB::fileExists(file)) return NULL;
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file);
        if (!node.valid()) return NULL;
        struct TexFinder : public osg::NodeVisitor
        {
            osg::Image* image;
            TexFinder() : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), image(NULL) {}
            void apply(osg::Node& n)
            {
                osg::StateSet* ss = n.getStateSet();
                if (ss && !image)
                {
                    osg::Texture* tex = dynamic_cast<osg::Texture*>(
                        ss->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
                    if (tex && tex->getNumImages() > 0 && tex->getImage(0)) image = tex->getImage(0);
                }
                traverse(n);
            }
        } finder;
        node->accept(finder);
        if (!finder.image) return NULL;
        osg::ref_ptr<osg::Image> img = new osg::Image(*finder.image, osg::CopyOp::SHALLOW_COPY);
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D(img.get());
        tex->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
        tex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
        tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
        tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
        _skyboxTexture = tex; return _skyboxTexture.get();
    }

    void RacingGame::loadNextStep()
    {
        if (_state != SCREEN_LOADING) return;
        if (_loadStep == 0)
        {
            _loadText = "Loading the circuit...";
            osg::ref_ptr<osgDB::Options> opt = new osgDB::Options;
            std::string file = _assetDir + "track/scene.glb";
            osg::ref_ptr<osg::Node> track = osgDB::readNodeFile(file, opt.get());
            if (!track.valid()) { OSG_WARN << "[GameRacing] Failed to load track: " << file << "\n"; }
            else
            {
                osg::ref_ptr<osg::ComputeBoundsVisitor> cbv = new osg::ComputeBoundsVisitor;
                track->accept(*cbv);
                osg::Matrix worldM = computeTrackWorldMatrix(cbv->getBoundingBox());
                _trackRoot = new osg::MatrixTransform; _trackRoot->setName("TrackRoot");
                _trackRoot->setMatrix(worldM); _trackRoot->addChild(track.get());
                _sceneRoot->addChild(_trackRoot.get());
                osg::BoundingBox wb = cbv->getBoundingBox();
                OSG_NOTICE << "[GameRacing] Track raw bounds: (" << wb.xMin() << "," << wb.yMin() << "," << wb.zMin()
                           << ") - (" << wb.xMax() << "," << wb.yMax() << "," << wb.zMax() << ")\n";
                osg::ref_ptr<osg::ComputeBoundsVisitor> cbv2 = new osg::ComputeBoundsVisitor;
                _trackRoot->accept(*cbv2);
                wb = cbv2->getBoundingBox();
                OSG_NOTICE << "[GameRacing] Track world bounds: (" << wb.xMin() << "," << wb.yMin() << "," << wb.zMin()
                           << ") - (" << wb.xMax() << "," << wb.yMax() << "," << wb.zMax() << ")\n";
                _sceneRoot->getOrCreateStateSet()->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
            }
        }
        else if (_loadStep == 1)
        {
            _loadText = "Building track colliders...";
            // Smooth collision ribbon along the racing line for the wheels
            TrackLine& line = getTrackLine(); int n = line.count(); int cols = 5;
            osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
            osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
            va->resize(n * cols);
            for (int i = 0; i < n; ++i)
            {
                const TrackLine::Point& p = line.points()[i];
                float l = -(p.left + 14.0f), r = p.right + 14.0f;
                const TrackLine::Point& np = line.points()[(i + 1) % n];
                osg::Vec2 dir(np.pos.x() - p.pos.x(), np.pos.y() - p.pos.y());
                float dl = dir.length(); if (dl > 1e-5f) dir /= dl;
                osg::Vec2 right(dir.y(), -dir.x());
                for (int c = 0; c < cols; ++c)
                {
                    float lat = l + (r - l) * (float)c / (float)(cols - 1);
                    (*va)[i * cols + c].set(p.pos.x() + right.x() * lat, p.pos.y() + right.y() * lat, p.pos.z());
                }
            }
            for (int i = 0; i < n; ++i)
            {
                int ni = (i + 1) % n;
                for (int c = 0; c < cols - 1; ++c)
                {
                    unsigned int a = i * cols + c, b = i * cols + c + 1;
                    unsigned int cc = ni * cols + c, d = ni * cols + c + 1;
                    de->push_back(a); de->push_back(b); de->push_back(cc);
                    de->push_back(b); de->push_back(d); de->push_back(cc);
                }
            }
            osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
            geom->setVertexArray(va.get()); geom->addPrimitiveSet(de.get());
            osg::ref_ptr<osg::Geode> geode = new osg::Geode; geode->addDrawable(geom.get());
            _groundNode = geode;

            // Rendered scene geometry (without road surfaces) for walls, barriers and terrain
            if (_trackRoot.valid())
            {
                ObstacleMeshCollector collector;
                _trackRoot->accept(collector);
                const std::vector<osg::Vec3>& verts = collector.getVertices();
                const std::vector<unsigned int>& tris = collector.getTriangles();
                if (!verts.empty() && !tris.empty())
                {
                    osg::ref_ptr<osg::Vec3Array> ova = new osg::Vec3Array(verts.begin(), verts.end());
                    osg::ref_ptr<osg::DrawElementsUInt> ode = new osg::DrawElementsUInt(GL_TRIANGLES);
                    ode->assign(tris.begin(), tris.end());
                    osg::ref_ptr<osg::Geometry> og = new osg::Geometry;
                    og->setVertexArray(ova.get()); og->addPrimitiveSet(ode.get());
                    osg::ref_ptr<osg::Geode> ogeode = new osg::Geode; ogeode->addDrawable(og.get());
                    _obstacleNode = ogeode;
                    OSG_NOTICE << "[GameRacing] Obstacle collider: " << (tris.size() / 3) << " triangles\n";
                }
            }
        }
        else if (_loadStep >= 2 && _loadStep < 7)
        {
            int idx = _loadStep - 2; const std::vector<VehicleSpec>& specs = getVehicleSpecs();
            if (idx < (int)specs.size())
            {
                _loadText = "Loading vehicle " + specs[idx].displayName + "...";
                osg::ref_ptr<osg::MatrixTransform> visual = createCarVisual(specs[idx].modelFile, specs[idx].color);
                if (visual.valid()) { _playerCarVisuals.resize(specs.size()); _playerCarVisuals[idx] = visual; }
            }
        }
        else if (_loadStep >= 7 && _loadStep < 11)
        {
            int idx = _loadStep - 7;
            static const char* aiFiles[4] = { "cars/ai-kysman.glb", "cars/ai-red.glb", "cars/ai-white.glb", "cars/ai-green.glb" };
            _loadText = "Loading rivals...";
            osg::ref_ptr<osg::MatrixTransform> visual = createCarVisual(aiFiles[idx], osg::Vec4(1,1,1,1));
            if (visual.valid()) { _aiCarVisuals.resize(4); _aiCarVisuals[idx] = visual; }
        }
        else if (_loadStep == 11)
        {
            _loadText = "Preparing the circuit...";
            _rivalMounts.resize(5);
            for (int i = 0; i < 5; ++i)
            {
                _rivalMounts[i] = new osg::MatrixTransform;
                _rivalMounts[i]->setName("RivalMount" + std::to_string(i));
                int mi = i % (int)_aiCarVisuals.size();
                if (mi >= 0 && mi < (int)_aiCarVisuals.size() && _aiCarVisuals[mi].valid())
                    _rivalMounts[i]->addChild(_aiCarVisuals[mi].get());
                _rivalMounts[i]->setNodeMask(1);
                _sceneRoot->addChild(_rivalMounts[i].get());
            }
            setupMenuRivals();
            selectPlayerCarVisual();
            _state = SCREEN_START; _loadProgress = 1.0f;
        }
        _loadStep++; _loadProgress = std::min(1.0f, (float)_loadStep / (float)_totalSteps);
        if (_loadStep >= _totalSteps) { _state = SCREEN_START; _loadProgress = 1.0f; }
    }

    osg::MatrixTransform* RacingGame::createCarVisual(const std::string& modelFile, const osg::Vec4& colorTint,
                                                      const osg::Vec3& targetSize)
    {
        std::string file = _assetDir + modelFile;
        if (!osgDB::fileExists(file)) { OSG_WARN << "[GameRacing] Missing car model: " << file << "\n"; return NULL; }
        osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file);
        if (!node.valid()) { OSG_WARN << "[GameRacing] Failed to load car: " << file << "\n"; return NULL; }
        osg::ref_ptr<osg::ComputeBoundsVisitor> cbv = new osg::ComputeBoundsVisitor;
        node->accept(*cbv);
        osg::BoundingBox bb = cbv->getBoundingBox();
        osg::Vec3 center = bb.center();
        osg::Vec3 size = bb._max - bb._min;
        float maxDim = std::max(size.x(), std::max(size.y(), size.z()));
        float scale = (maxDim > 1e-5f) ? (std::max(targetSize.x(), std::max(targetSize.y(), targetSize.z())) / maxDim) : 1.0f;
        osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
        // Center the model and scale it to the target size; local +X is forward, +Z is up.
        mt->setMatrix(osg::Matrix::translate(-center) * osg::Matrix::scale(scale, scale, scale));
        mt->addChild(node.get());
        return mt.release();
    }

    void RacingGame::selectPlayerCarVisual()
    {
        const std::vector<VehicleSpec>& specs = getVehicleSpecs();
        if (_selectedVehicle < 0 || _selectedVehicle >= (int)specs.size()) return;
        if (_selectedVehicle >= (int)_playerCarVisuals.size() || !_playerCarVisuals[_selectedVehicle].valid()) return;
        _playerMount->removeChildren(0, _playerMount->getNumChildren());
        _playerMount->addChild(_playerCarVisuals[_selectedVehicle].get());
    }

    void RacingGame::setSelectedVehicle(int i)
    {
        const std::vector<VehicleSpec>& specs = getVehicleSpecs();
        if (i < 0 || i >= (int)specs.size()) return;
        _selectedVehicle = i; selectPlayerCarVisual();
    }

    void RacingGame::setupMenuRivals()
    {
        static const char* names[5] = { "VOLT", "NOVA", "BLAZE", "ORION", "PIXEL" };
        static const float pace[5] = { 0.984f, 0.980f, 0.984f, 0.974f, 0.972f };
        static const int models[5] = { 0, 1, 2, 3, 0 };
        static const float lat[5] = { -3.0f, 4.0f, -4.0f, 2.0f, -1.0f };
        _rivals.clear(); _rivalNames.clear();
        for (int i = 0; i < 5; ++i)
        {
            RivalState r; r.name = names[i]; r.modelIndex = models[i];
            r.skill = pace[i];
            r.topSpeed = 179.0f * r.skill; r.accel = 42.0f * r.skill; r.corner = 0.87f * r.skill;
            r.profile = getTrackLine().speedProfile(r.topSpeed, r.corner, 70.0f);
            r.progress = 2700.0f - i * 26.0f; r.lateral = lat[i]; r.targetLateral = r.lateral;
            r.speed = 120.0f; r.reaction = 0.0f; r.finished = false; r.finishTime = -1.0;
            _rivals.push_back(r); _rivalNames.push_back(r.name);
        }
        _menuTime = 0.0f; _menuShot = -1;
        for (size_t i = 0; i < _rivals.size() && i < _rivalMounts.size(); ++i)
        {
            _rivalMounts[i]->setNodeMask(1);
            _rivals[i].progress = 2700.0f - i * 26.0f;
        }
    }

    void RacingGame::setupRaceRivals()
    {
        static const char* names[5] = { "VOLT", "NOVA", "BLAZE", "ORION", "PIXEL" };
        static const float pace[5] = { 0.984f, 0.980f, 0.984f, 0.974f, 0.972f };
        static const float attack[5] = { 0.5f, 0.95f, 0.8f, 0.35f, 0.5f };
        static const float defend[5] = { 0.5f, 0.4f, 0.3f, 0.95f, 0.5f };
        static const float errors[5] = { 0.012f, 0.03f, 0.055f, 0.015f, 0.008f };
        static const int models[5] = { 0, 1, 2, 3, 0 };
        static const float baseTop[3] = { 157.0f, 179.0f, 188.0f };
        static const float baseCorner[3] = { 0.70f, 0.87f, 0.93f };
        static const float baseAccel[3] = { 33.0f, 42.0f, 46.0f };
        static const float baseErr[3] = { 1.6f, 1.0f, 0.5f };
        int lvl = std::max(0, std::min(2, _options.level));
        if (_grid.empty())
        {
            _grid.clear();
            std::vector<std::string> shuffled; for (int i = 0; i < 5; ++i) shuffled.push_back(names[i]);
            for (int i = (int)shuffled.size() - 1; i > 0; --i)
            {
                int j = (int)(rand() % (i + 1)); std::swap(shuffled[i], shuffled[j]);
            }
            for (size_t i = 0; i < shuffled.size(); ++i) _grid.push_back(shuffled[i]);
            _grid.push_back("me");
        }
        int mySlot = 0; for (size_t i = 0; i < _grid.size(); ++i) if (_grid[i] == "me") mySlot = (int)i;
        _rivals.clear();
        for (int i = 0; i < 5; ++i)
        {
            RivalState r; r.name = names[i]; r.modelIndex = models[i];
            r.attack = attack[i]; r.defend = defend[i]; r.errors = errors[i] * baseErr[lvl];
            r.skill = pace[i] + ((float)rand() / (float)RAND_MAX - 0.5f) * 0.02f;
            r.topSpeed = baseTop[lvl] * r.skill; r.accel = baseAccel[lvl] * r.skill; r.corner = baseCorner[lvl] * r.skill;
            r.profile = getTrackLine().speedProfile(r.topSpeed, r.corner, 70.0f);
            int slot = 5; for (size_t k = 0; k < _grid.size(); ++k) if (_grid[k] == names[i]) slot = (int)k;
            int ahead = mySlot - slot;
            r.progress = ahead * kGridGap;
            r.lateral = (ahead % 2) ? 4.5f : -4.5f; r.targetLateral = r.lateral;
            r.speed = 0.0f; r.reaction = 0.15f + 0.35f * ((float)rand() / (float)RAND_MAX);
            r.finished = false; r.finishTime = -1.0; r.gridIndex = slot;
            _rivals.push_back(r);
        }
        for (size_t i = 0; i < _rivalMounts.size() && i < _rivals.size(); ++i)
        {
            _rivalMounts[i]->removeChildren(0, _rivalMounts[i]->getNumChildren());
            int modelIdx = _rivals[i].modelIndex % (int)_aiCarVisuals.size();
            if (modelIdx >= 0 && _aiCarVisuals[modelIdx].valid())
                _rivalMounts[i]->addChild(_aiCarVisuals[modelIdx].get());
            _rivalMounts[i]->setNodeMask(1);
        }
        std::string summary;
        for (size_t i = 0; i < _grid.size(); ++i) { if (i) summary += " > "; summary += _grid[i] == "me" ? (_nickname.empty() ? "YOU" : _nickname) : _grid[i]; }
        _gridSummary = summary;
    }

    void RacingGame::updateMenuRivals(double dt)
    {
        TrackLine& line = getTrackLine();
        for (size_t i = 0; i < _rivals.size(); ++i)
        {
            RivalState& car = _rivals[i];
            float s = line.wrap(car.progress);
            int idx = line.indexAt(s);
            float target = car.profile.empty() ? car.topSpeed : car.profile[idx];
            // simple lateral breathing so the pack does not overlap exactly
            float want = (i % 2 ? 4.0f : -4.0f) * 0.7f;
            car.lateral += (want - car.lateral) * std::min(1.0f, (float)dt * 1.2f);
            if (car.speed < target) car.speed = std::min(target, car.speed + car.accel * std::pow(std::max(0.02f, 1.0f - car.speed / (car.topSpeed * 1.02f)), 0.62f) * (float)dt);
            else car.speed = std::max(target, car.speed - 70.0f * (float)dt);
            car.progress += car.speed * (float)dt;
            if (car.progress > line.length() * 0.8f) { /* keep looping in menu */ }
        }
        // loop cars around the track without stopping
        for (size_t i = 0; i < _rivals.size(); ++i)
            if (_rivals[i].progress > line.length() * 1.15f) _rivals[i].progress -= line.length();
    }

    void RacingGame::updateRaceRivals(double dt)
    {
        TrackLine& line = getTrackLine();
        float totalDistance = (float)_options.laps * line.length();
        for (size_t i = 0; i < _rivals.size(); ++i)
        {
            RivalState& car = _rivals[i];
            if (!_lightsOut) { car.speed = 0.0f; continue; }
            if (_raceClock < car.reaction) { car.speed = 0.0f; continue; }
            if (car.finished)
            {
                car.speed = std::max(60.0f, car.speed - 45.0f * (float)dt);
                car.progress += car.speed * (float)dt;
                continue;
            }
            float s = line.wrap(car.progress);
            int idx = line.indexAt(s);
            float target = car.profile.empty() ? car.topSpeed : car.profile[idx];
            float left = line.points()[idx].left, right = line.points()[idx].right;

            // Avoidance against other rivals and the player
            float wantedLat = (i % 2 ? 3.0f : -3.0f) * 0.55f;
            auto consider = [&](float oProgress, float oLateral, float oSpeed)
            {
                float gap = line.wrap(oProgress - car.progress);
                if (gap > line.length() * 0.5f) gap -= line.length();
                if (gap > 0.0f && gap < 14.0f + car.speed * 0.65f && std::fabs(oLateral - car.lateral) < 4.5f)
                {
                    float side = (car.lateral >= oLateral) ? 1.0f : -1.0f;
                    wantedLat = oLateral + side * 5.2f;
                    if (gap < 8.0f) target = std::min(target, std::max(20.0f, oSpeed * 0.94f));
                }
            };
            for (size_t j = 0; j < _rivals.size(); ++j)
            {
                if (j == i) continue;
                consider(_rivals[j].progress, _rivals[j].lateral, _rivals[j].speed);
            }
            if (_qualifying == false)
                consider(_playerProgress, _playerLoc.lateral, _playerSpeed);
            wantedLat = std::max(-(left - 2.5f), std::min(right - 2.5f, wantedLat));
            float maxSide = std::max(1.5f, std::min(9.0f, car.speed * 0.12f)) * (float)dt;
            float dl = wantedLat - car.targetLateral;
            car.targetLateral += std::max(-maxSide, std::min(maxSide, dl));
            maxSide = std::max(1.5f, std::min(10.0f, car.speed * 0.16f)) * (float)dt;
            dl = car.targetLateral - car.lateral;
            car.lateral += std::max(-maxSide, std::min(maxSide, dl));

            float grip = 1.0f - std::min(0.08f, _options.laps > 1 ? (float)(_raceClock / 200.0) * 0.04f : 0.0f);
            if (car.speed < target)
                car.speed = std::min(target, car.speed + car.accel * grip *
                                     std::pow(std::max(0.02f, 1.0f - car.speed / (car.topSpeed * 1.02f)), 0.62f) * (float)dt);
            else car.speed = std::max(target, car.speed - 70.0f * (float)dt);
            car.progress += car.speed * (float)dt;
            if (car.progress >= totalDistance)
            {
                float over = car.progress - totalDistance;
                car.progress = totalDistance;
                car.finished = true;
                car.finishTime = _raceClock - over / std::max(1.0f, car.speed);
            }
        }
        (void)totalDistance;
    }

    void RacingGame::updateRivalVisuals()
    {
        TrackLine& line = getTrackLine();
        for (size_t i = 0; i < _rivals.size() && i < _rivalMounts.size(); ++i)
        {
            TrackPose pose = line.sample(_rivals[i].progress, _rivals[i].lateral);
            _rivalMounts[i]->setMatrix(makeCarPoseMatrix(pose, 1.05f));
        }
    }

    void RacingGame::placePlayerAtStart()
    {
        TrackLine& line = getTrackLine();
        TrackLine::Location loc = line.locate(kStartPosition.x(), kStartPosition.y());
        _playerLoc = loc;
        _playerLoc.lateral = 0.0f;
        placePlayerAtTrackLocation(_playerLoc);
    }

    void RacingGame::placePlayerAtTrackLocation(const TrackLine::Location& loc)
    {
        TrackPose pose = getTrackLine().sample(loc.s, 0.0f);
        osg::Matrix start = makeChassisMatrix(pose, kChassisCenterZ);
        buildPhysicsWorld(start);
        _playerWorldPos = pose.pos;
        _playerHeading = pose.heading;
        _playerSpeed = 0.0f; _gear = 1; _playerSteer = 0.0f;
        _prevPlayerPos.set(pose.pos.x(), pose.pos.y());
        _playerLoc = getTrackLine().locate(pose.pos.x(), pose.pos.y());
        _playerLoc.lateral = 0.0f;
    }

    void RacingGame::buildPhysicsWorld(const osg::Matrix& startMatrix)
    {
        _vehicle.reset(); _physics = NULL;
        osg::ref_ptr<PhysicsEngine> pe = new PhysicsEngine;
        pe->setGravity(osg::Vec3(0.0f, 0.0f, -9.8f));
        // Smooth ribbon for the wheels, plus the rendered scene geometry (walls, barriers and
        // terrain) as static obstacles so the collision world matches what is displayed
        osg::Timer_t t0 = osg::Timer::instance()->tick();
        PhysicsEngine::ShapeSetting gs; gs.friction = 4.0f; gs.restitution = 0.0f;
        if (_groundNode.valid())
        {
            osg::ref_ptr<CollisionShapeBase> groundShape = pe->createPhysicsTriangleMesh(_groundNode.get());
            if (groundShape.valid()) pe->addRigidBody("ground", groundShape.get(), 0.0f, osg::Matrix(), false, &gs);
            else OSG_WARN << "[GameRacing] Failed to create track collision mesh\n";
        }
        if (_obstacleNode.valid())
        {
            osg::ref_ptr<CollisionShapeBase> obsShape = pe->createPhysicsTriangleMesh(_obstacleNode.get());
            if (obsShape.valid()) pe->addRigidBody("obstacles", obsShape.get(), 0.0f, osg::Matrix(), false, &gs);
            else OSG_WARN << "[GameRacing] Failed to create obstacle collision mesh\n";
        }
        OSG_NOTICE << "[GameRacing] Track colliders built in "
                   << osg::Timer::instance()->delta_m(t0, osg::Timer::instance()->tick()) << " ms\n";
        _vehicle.reset(new VehiclePhysics);
        _vehicle->create(pe.get(), startMatrix, kChassisHalfL);
        _physics = pe;
        _prevCarMatrix = _currCarMatrix = _vehicle->transform();
        _hasCarState = true; _interpAlpha = 0.0f;
    }

    void RacingGame::enterGarage()
    {
        _state = SCREEN_GARAGE; _paused = false; _showHelp = false; _garageAngle = 2.5f;
        _playerMount->setNodeMask(1);
        for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(0);
        if (_physics.valid()) { /* free physics while in showroom */ _vehicle.reset(); _physics = NULL; }
        _playerWorldPos = getTrackLine().sample(getTrackLine().locate(kStartPosition.x(), kStartPosition.y()).s, 0.0f).pos;
        placePlayerAtStart(); // creates physics too; we keep it paused until race start
    }

    void RacingGame::backToStart()
    {
        _state = SCREEN_START; _paused = false; _showHelp = false;
        _playerMount->setNodeMask(0);
        if (_physics.valid()) { _vehicle.reset(); _physics = NULL; }
        setupMenuRivals();
        for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(1);
    }

    void RacingGame::startEvent()
    {
        _showHelp = false; _paused = false; _resultRows.clear();
        _timing.reset(); _totalSessionTime = 0.0; _tyreWear = 0.0f; _ersCharge = 0.85f;
        _playerThrottle = _playerBrake = _playerSteer = 0.0f; _wrongWay = false; _offTrack = false;
        _raceFinished = false;
        if (_options.mode == MODE_RACE && _options.quali)
        {
            _grid.clear(); _qualiTimes.clear();
            beginRaceSession(true, true);
        }
        else
        {
            _grid.clear(); _qualifying = false;
            if (_options.mode == MODE_RACE) setupRaceRivals();
            beginRaceSession(false, true);
        }
    }

    void RacingGame::beginRaceSession(bool quali, bool fromLights)
    {
        _qualifying = quali; _state = SCREEN_RACE; _paused = false; _resultRows.clear();
        _timing.reset(); _sessionTime = 0.0; _raceClock = 0.0; _totalSessionTime = 0.0;
        _raceFinished = false; _playerPosition = 1; _gear = 1; _playerSteer = 0.0f;
        _playerThrottle = _playerBrake = 0.0f; _ersCharge = 0.85f; _ersBoost = false;
        _tyreWear = 0.0f; _wrongWay = false; _offTrack = false; _wrongWayTime = 0.0f;
        _playerMount->setNodeMask(1);
        for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(0);
        if (!quali && _options.mode == MODE_RACE)
        {
            if (_rivals.size() != 5) setupRaceRivals();
            for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(1);
            updateRivalVisuals();
        }
        else if (quali)
        {
            // simulate rivals' qualifying lap times offline using their profiles
            setupRaceRivals();
            static const char* names[5] = { "VOLT", "NOVA", "BLAZE", "ORION", "PIXEL" };
            for (int i = 0; i < 5; ++i)
            {
                double t = simulateAILapTime(_rivals[i].profile, _rivals[i].topSpeed, _rivals[i].accel);
                _qualiTimes.push_back(std::make_pair(std::string(names[i]), t));
            }
        }
        placePlayerAtStart();
        updatePlayerVisual();

        // Lights sequence
        _lightsActive = true; _lightsOut = false; _lightsOutRung = false; _lightsTime = 0.0; _lightsStep = 0;
        _lightsAt[0] = 1.4;
        for (int i = 1; i < 6; ++i) _lightsAt[i] = _lightsAt[i - 1] + 0.75 + 0.25 * ((double)rand() / RAND_MAX);
        _simAccumulator = 0.0; _reactionTimer = 0.0;
        clearToasts();
        if (fromLights) OSG_NOTICE << "[GameRacing] Lights sequence started (" << (quali ? "qualifying" : "race") << ")\n";
    }

    void RacingGame::startRaceFromGrid()
    {
        _resultRows.clear(); _state = SCREEN_RACE; _paused = false; _showHelp = false;
        _qualifying = false;
        if (_grid.empty()) { _grid.clear(); for (int i = 0; i < 5; ++i) _grid.push_back(""); _grid.push_back("me"); }
        if (_options.mode == MODE_RACE)
        {
            setupRaceRivals();
            for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(1);
        }
        else { _grid.clear(); setupRaceRivals(); for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(0); }
        beginRaceSession(false, true);
    }

    void RacingGame::restartCurrent()
    {
        _paused = false; _resultRows.clear();
        _timing.reset(); _totalSessionTime = 0.0; _tyreWear = 0.0f; _ersCharge = 0.85f;
        if (_qualifying) { startEvent(); }
        else startRaceFromGrid();
    }

    void RacingGame::retryQualifying()
    {
        _resultRows.clear(); _paused = false;
        _grid.clear(); _qualiTimes.clear();
        beginRaceSession(true, true);
    }

    void RacingGame::changeVehicle()
    {
        _paused = false; _resultRows.clear(); _state = SCREEN_GARAGE;
        _playerMount->setNodeMask(1);
        for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(0);
        if (_physics.valid()) { _vehicle.reset(); _physics = NULL; }
        placePlayerAtStart();
        _garageAngle = 2.5f;
    }

    void RacingGame::togglePause()
    {
        if (_state != SCREEN_RACE || _resultRows.size() > 0) return;
        _paused = !_paused;
    }

    float RacingGame::playerSpeedKmh() const
    { return std::fabs(_playerSpeed) * (100.0f / 60.0f); }

    double RacingGame::simulateAILapTime(const std::vector<float>& profile, float top, float accel) const
    {
        if (profile.empty()) return 90.0;
        TrackLine& line = getTrackLine();
        float dt = 1.0f / 30.0f; float progress = 0.0f, speed = 0.0f; double t = 0.0;
        int guard = 0;
        while (progress < line.length() && guard++ < 60000)
        {
            int idx = line.indexAt(line.wrap(progress));
            float target = profile[idx];
            if (speed < target) speed = std::min(target, speed + accel * std::pow(std::max(0.02f, 1.0f - speed / (top * 1.02f)), 0.62f) * dt);
            else speed = std::max(target, speed - 70.0f * dt);
            progress += speed * dt; t += dt;
        }
        return t;
    }

    static std::string formatTimeStr(double sec)
    {
        if (sec < 0.0) return "--";
        int m = (int)(sec / 60.0); double s = sec - m * 60.0;
        std::ostringstream oss; oss << m << ":" << std::fixed << std::setprecision(2) << (s < 10.0 ? "0" : "") << s;
        return oss.str();
    }

    void RacingGame::finishQualifying(double lapTime)
    {
        _raceFinished = true; _qualifying = false; _state = SCREEN_RESULT; _resultType = RESULT_QUALI;
        std::vector<std::pair<std::string, double>> rows = _qualiTimes;
        rows.push_back(std::make_pair(std::string("me"), lapTime));
        std::sort(rows.begin(), rows.end(), [](const std::pair<std::string, double>& a,
                                               const std::pair<std::string, double>& b) { return a.second < b.second; });
        _grid.clear();
        for (size_t i = 0; i < rows.size(); ++i) _grid.push_back(rows[i].first);
        int place = 1; for (size_t i = 0; i < rows.size(); ++i) if (rows[i].first == "me") place = (int)i + 1;
        _resultTitleText = (place == 1) ? "Pole position!" : ("You start P" + std::to_string(place));
        _resultDesc = "Your lap " + formatTimeStr(lapTime);
        if (place > 1) _resultDesc += "  |  Pole " + rows[0].first + " " + formatTimeStr(rows[0].second);
        _resultRows.clear(); _resultNextLabel = "Start race";
        for (size_t i = 0; i < rows.size(); ++i)
        {
            ResultRow r; r.me = (rows[i].first == "me");
            r.pos = "P" + std::to_string(i + 1);
            r.name = r.me ? (_nickname.empty() ? "YOU" : _nickname) : rows[i].first;
            if (i == 0) r.time = formatTimeStr(rows[i].second);
            else { std::ostringstream oss; oss << "+" << std::fixed << std::setprecision(2) << (rows[i].second - rows[0].second) << "s"; r.time = oss.str(); }
            _resultRows.push_back(r);
        }
        // Show rivals again for the upcoming race grid
        for (size_t i = 0; i < _rivalMounts.size(); ++i) _rivalMounts[i]->setNodeMask(1);
        _rivals.clear(); _rivals.resize(0);
        setupRaceRivals();
        updateRivalVisuals();
    }

    void RacingGame::updateResultRowsForRace()
    {
        struct Entry { std::string name; double progress; double finish; bool me; float speed; };
        std::vector<Entry> list;
        float total = (float)_options.laps * getTrackLine().length();
        for (size_t i = 0; i < _rivals.size(); ++i)
        {
            Entry e; e.name = _rivals[i].name; e.progress = _rivals[i].progress;
            e.finish = _rivals[i].finishTime; e.me = false; e.speed = _rivals[i].speed; list.push_back(e);
        }
        Entry me; me.name = _nickname.empty() ? "YOU" : _nickname;
        me.progress = total; me.finish = _raceClock; me.me = true; me.speed = _playerSpeed; list.push_back(me);
        std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b)
        {
            bool af = a.finish >= 0.0, bf = b.finish >= 0.0;
            if (af && bf) return a.finish < b.finish;
            if (af != bf) return af;
            return a.progress > b.progress;
        });
        double winnerTime = _raceClock;
        for (size_t i = 0; i < list.size(); ++i)
        {
            if (list[i].finish >= 0.0) { winnerTime = list[i].finish; break; }
            if (list[i].me) { winnerTime = _raceClock; }
        }
        _resultRows.clear();
        for (size_t i = 0; i < list.size(); ++i)
        {
            ResultRow r; r.me = list[i].me; r.pos = "P" + std::to_string(i + 1); r.name = list[i].name;
            double t = list[i].finish;
            if (t < 0.0)
            {
                double remaining = std::max(0.0, (double)total - list[i].progress);
                double avg = std::max(1.0, list[i].progress / std::max(0.1, _raceClock));
                t = _raceClock + remaining / avg;
            }
            if (i == 0) r.time = formatTimeStr(t);
            else { std::ostringstream oss; oss << "+" << std::fixed << std::setprecision(2) << (t - winnerTime) << "s"; r.time = oss.str(); }
            _resultRows.push_back(r);
            if (list[i].me) _playerPosition = (int)i + 1;
        }
    }

    void RacingGame::finishRace()
    {
        _raceFinished = true; _state = SCREEN_RESULT;
        _resultType = (_options.mode == MODE_TIME) ? RESULT_TIME : RESULT_RACE;
        updateResultRowsForRace();
        if (_resultType == RESULT_TIME)
        {
            _resultTitleText = "Time Attack";
            _resultDesc = "Your best lap " + formatTimeStr(_timing.bestLap);
            _resultNextLabel = "Race again";
        }
        else
        {
            _resultTitleText = (_playerPosition == 1) ? "You win!" : ("Finished P" + std::to_string(_playerPosition));
            _resultDesc = "Your best lap " + formatTimeStr(_timing.bestLap);
            _resultNextLabel = "Race again";
        }
    }

    void RacingGame::clearToasts()
    { _toasts.clear(); }

    void RacingGame::showToast(const std::string& text, int style, double duration)
    {
        ToastMessage t; t.text = text; t.startTime = nowSeconds(); t.duration = duration; t.style = style;
        _toasts.push_back(t);
        if (_toasts.size() > 3) _toasts.erase(_toasts.begin());
    }

    const std::string& RacingGame::toastText() const
    {
        double now = nowSeconds(); _toastText.clear(); _toastStyle = 0;
        for (size_t i = 0; i < _toasts.size(); ++i)
        {
            if (now - _toasts[i].startTime <= _toasts[i].duration)
            { _toastText = _toasts[i].text; _toastStyle = _toasts[i].style; }
        }
        return _toastText;
    }

    float RacingGame::toastAlpha() const
    {
        double now = nowSeconds(); float best = 0.0f;
        for (size_t i = 0; i < _toasts.size(); ++i)
        {
            double dt = now - _toasts[i].startTime;
            if (dt < 0.0 || dt > _toasts[i].duration) continue;
            float a = 1.0f;
            if (dt < 0.2) a = (float)(dt / 0.2);
            else if (_toasts[i].duration - dt < 0.4) a = (float)((_toasts[i].duration - dt) / 0.4);
            best = std::max(best, a);
        }
        return best;
    }

    void RacingGame::updateLights(double dt)
    {
        if (!_lightsActive) return;
        _lightsTime += dt;
        if (_lightsStep <= 5 && _lightsTime >= _lightsAt[_lightsStep])
        {
            if (_lightsStep < 5)
            {
                _lightsStep++;
            }
            else
            {
                _lightsStep++; _lightsOut = true; _lightsOutRung = true;
                _raceClock = 0.0; _sessionTime = 0.0; _raceStartTime = 0.0;
                _playerLapStartS = 0.0f;
                if (_qualifying) showToast("QUALIFYING  One lap sets your grid position", 0, 4.0);
                else showToast("GO!", 1, 1.0);
            }
        }
        if (_lightsStep > 5 && _lightsTime >= _lightsAt[5] + 0.5)
            _lightsActive = false;
    }

    void RacingGame::getLightsState(bool columns[5]) const
    {
        for (int i = 0; i < 5; ++i) columns[i] = (_lightsStep > i);
    }

    void RacingGame::update(double dt)
    {
        _frameTime += dt;
        if (_state == SCREEN_LOADING) return;
        if (_state == SCREEN_START)
        {
            _menuTime += (float)dt;
            updateMenuRivals(dt);
            updateRivalVisuals();
            _playerMount->setNodeMask(0);
            return;
        }
        if (_state == SCREEN_GARAGE)
        {
            _garageAngle += (float)dt * 0.25f;
            _playerMount->setNodeMask(1);
            TrackLine& line = getTrackLine();
            TrackLine::Location loc = line.locate(kStartPosition.x(), kStartPosition.y());
            TrackPose pose = line.sample(loc.s, 0.0f);
            _playerMount->setMatrix(makeCarPoseMatrix(pose, 1.05f));
            _playerWorldPos = pose.pos; _playerHeading = pose.heading;
            return;
        }
        if (_state != SCREEN_RACE) return;
        if (_paused) return;

        _simAccumulator += dt;
        const double SIM_STEP = 1.0 / 60.0;
        int iter = 0;
        while (_simAccumulator >= SIM_STEP && iter++ < 5)
        {
            _simAccumulator -= SIM_STEP;
            updateSimulation(SIM_STEP);
        }
        _interpAlpha = (float)std::max(0.0, std::min(1.0, _simAccumulator / SIM_STEP));
        updatePlayerVisual();
    }

    void RacingGame::updateSimulation(double dt)
    {
        TrackLine& line = getTrackLine();
        updateLights(dt);

        // throttle/brake/steering from input; frozen during lights
        bool frozen = _lightsActive && !_lightsOut;
        float throttle = 0.0f, brake = 0.0f, steer = 0.0f; bool ersWant = false;
        if (!frozen && _state == SCREEN_RACE && !_raceFinished)
        {
            if (_input.throttle) throttle = 1.0f;
            if (_input.brake) brake = 1.0f;
            if (_input.steerLeft) steer -= 1.0f;
            if (_input.steerRight) steer += 1.0f;
            if (std::fabs(_input.steer) > 0.001f) steer = std::max(-1.0f, std::min(1.0f, _input.steer));
            ersWant = _input.ers;
        }
        else if (frozen) brake = 1.0f;

        if (_vehicle && _physics)
        {
            const std::vector<VehicleSpec>& specs = getVehicleSpecs();
            const VehicleSpec& spec = specs[_selectedVehicle];
            bool raceMode = (_options.mode == MODE_RACE);
            float topKmh = raceMode ? spec.raceTopKmh : spec.topSpeedKmh;
            float accelMult = raceMode ? spec.raceAccelMultiplier : spec.accelMultiplier;
            float maxSpeed = topKmh * 0.6f;
            float grip = 1.0f;
            static const float tyreGrip[3] = { 1.045f, 1.0f, 0.965f };
            float compoundGrip = tyreGrip[std::max(0, std::min(2, _options.tyre))];
            float wearFactor = 1.0f - 0.05f * std::min(1.5f, _tyreWear) - 0.13f * std::pow(std::min(1.5f, _tyreWear), 3.0f);
            grip *= compoundGrip * wearFactor;

            // ERS boost
            bool boosting = ersWant && _ersCharge > 0.02f && throttle > 0.0f && !frozen;
            if (boosting) _ersCharge = std::max(0.0f, _ersCharge - (float)dt * 0.30f * spec.drain);
            else _ersCharge = std::min(1.0f, _ersCharge + (float)dt * (brake > 0.05f ? 0.18f : 0.025f) * spec.refill);
            _ersBoost = boosting;
            if (boosting) { maxSpeed *= 1.08f; }

            // off-track check from lateral position
            if (_playerLoc.index >= 0 && _playerLoc.index < line.count())
            {
                float left = line.points()[_playerLoc.index].left, right = line.points()[_playerLoc.index].right;
                _offTrack = (_playerLoc.lateral < -left - 1.5f || _playerLoc.lateral > right + 1.5f);
            }
            if (_offTrack) { grip *= 0.55f; maxSpeed *= 0.72f; }

            // steer smoothing similar to original keyboard response
            float targetSteer = steer;
            _playerSteer += (targetSteer - _playerSteer) * std::min(1.0f, (float)dt * (targetSteer == 0.0f ? 6.0f : 4.0f));
            if (std::fabs(_playerSteer) < 0.01f) _playerSteer = 0.0f;
            _playerThrottle = throttle; _playerBrake = brake;

            _prevCarMatrix = _currCarMatrix;
            _vehicle->applyInput(throttle, brake, _playerSteer, (float)dt, maxSpeed, accelMult, grip,
                                 boosting, _offTrack, frozen);
            _physics->advance((float)dt, 4);

            osg::Matrix cm = _vehicle->transform();
            _currCarMatrix = cm; _hasCarState = true;
            _playerWorldPos = cm.getTrans();
            osg::Vec3 fwd = _vehicle->forward();
            _playerHeading = std::atan2(fwd.y(), fwd.x());
            _playerSpeed = _vehicle->signedSpeed();

            // gear simulation (8-speed display)
            static const float gearMax[8] = { 0.30f, 0.52f, 0.68f, 1.00f, 1.42f, 1.90f, 2.50f, 3.6f };
            float maxInternal = topKmh / 100.0f;
            float spdInternal = std::fabs(_playerSpeed) / 60.0f;
            if (_playerSpeed < -0.5f) _gear = 0;
            else
            {
                int g = 1; while (g < 8 && spdInternal > gearMax[g - 1] * 0.82f) ++g;
                _gear = g;
            }
            if (_raceClock > 0.0)
            {
                _tyreWear += std::fabs(_playerSpeed) * (float)dt / (line.length() * 3.4f) *
                             (raceMode ? 1.0f : 0.0f);
            }

            // Update player location/progress and timing
            int prevIdx = _playerLoc.index;
            _playerLoc = line.locate(_playerWorldPos.x(), _playerWorldPos.y(), prevIdx);
            osg::Vec2 currPos(_playerWorldPos.x(), _playerWorldPos.y());
            bool behindLine = !_timing.hasLeftFinishLine || (_timing.nextSplit == 1 && _playerLoc.s > line.length() * 0.9f);
            _playerProgress = (_timing.lapCount - 1) * line.length() + _playerLoc.s -
                              (behindLine && _playerLoc.s > line.length() * 0.5f ? line.length() : 0.0f);

            if (_lightsOut && !_raceFinished && !frozen)
            {
                _raceClock += dt; _sessionTime += dt; _totalSessionTime += dt;
                int events = _timing.update(_sessionTime, _prevPlayerPos, currPos);
                if (events & 8) { /* first finish line crossing starts the lap */ }
                if (events & (1 | 2 | 4) && _timing.lastSplitIndex >= 0)
                {
                    // handled in UI via timing fields
                }
                if (events & 4)
                {
                    double lapTime = _timing.lastLapTime;
                    if (_qualifying) { finishQualifying(lapTime); updatePlayerVisual(); return; }
                    else if (_options.mode == MODE_TIME)
                    {
                        showToast("NEW BEST LAP  " + formatTimeStr(lapTime), 1, 2.5);
                        if (_timing.lapCount - 1 >= _options.laps) { finishRace(); return; }
                    }
                    else
                    {
                        showToast("LAP " + std::to_string(_timing.lapCount - 1) + "  " + formatTimeStr(lapTime), 0, 2.5);
                        if (_timing.lapCount - 1 >= _options.laps) { finishRace(); return; }
                    }
                }
                // wrong way detection
                TrackPose pose = line.sample(_playerLoc.s, 0.0f);
                float dot = std::cos(_playerHeading - pose.heading);
                bool wrong = (_playerSpeed > 8.0f && dot < -0.3f);
                _wrongWayTime = wrong ? _wrongWayTime + (float)dt : 0.0f;
                _wrongWay = _wrongWayTime > 1.0f;
                if (_wrongWay && nowSeconds() - _lastWrongWayToast > 2.5)
                { showToast("WRONG WAY", 2, 1.2); _lastWrongWayToast = nowSeconds(); }
            }
            _prevPlayerPos = currPos;
            // Recover automatically if the car leaves the collision ribbon and falls off the world
            if (!_raceFinished && _playerWorldPos.z() < line.sample(_playerLoc.s, 0.0f).pos.z() - 15.0f)
            { resetToTrack(); return; }

            if (_options.mode == MODE_RACE && !_qualifying)
            {
                updateRaceRivals((float)dt);
                updateRivalVisuals();
                // rank
                float total = (float)_options.laps * line.length();
                struct R { bool me; float progress; double finish; };
                std::vector<R> list;
                for (size_t i = 0; i < _rivals.size(); ++i)
                { R r; r.me = false; r.progress = _rivals[i].progress; r.finish = _rivals[i].finished ? _rivals[i].finishTime : -1.0; list.push_back(r); }
                R me; me.me = true; me.progress = _playerProgress; me.finish = _raceFinished ? _raceClock : -1.0; list.push_back(me);
                (void)total;
                std::sort(list.begin(), list.end(), [](const R& a, const R& b)
                {
                    bool af = a.finish >= 0.0, bf = b.finish >= 0.0;
                    if (af && bf) return a.finish < b.finish;
                    if (af != bf) return af;
                    return a.progress > b.progress;
                });
                for (size_t i = 0; i < list.size(); ++i) if (list[i].me) _playerPosition = (int)i + 1;
            }
        }
    }

    osg::Matrix RacingGame::interpolatedCarMatrix() const
    {
        if (!_hasCarState) return _currCarMatrix;
        float a = std::max(0.0f, std::min(1.0f, _interpAlpha));
        osg::Vec3 p0 = _prevCarMatrix.getTrans(), p1 = _currCarMatrix.getTrans();
        osg::Quat q0 = _prevCarMatrix.getRotate(), q1 = _currCarMatrix.getRotate();
        float dot = q0.x() * q1.x() + q0.y() * q1.y() + q0.z() * q1.z() + q0.w() * q1.w();
        if (dot < 0.0f) q1 = osg::Quat(-q1.x(), -q1.y(), -q1.z(), -q1.w());
        osg::Quat q; q.slerp(a, q0, q1);
        double qlen = std::sqrt(q.x() * q.x() + q.y() * q.y() + q.z() * q.z() + q.w() * q.w());
        if (qlen > 1e-9) q = osg::Quat(q.x() / qlen, q.y() / qlen, q.z() / qlen, q.w() / qlen);
        return osg::Matrix::rotate(q) * osg::Matrix::translate(p0 + (p1 - p0) * a);
    }

    void RacingGame::updatePlayerVisual()
    {
        if (_state != SCREEN_RACE && _state != SCREEN_RESULT) return;
        if (_vehicle && _physics)
        {
            _playerMount->setNodeMask(1);
            _playerMount->setMatrix(interpolatedCarMatrix());
        }
    }

    void RacingGame::debugSkipLights()
    {
        if (!_lightsActive) return;
        _lightsStep = 6; _lightsOut = true; _lightsActive = false;
        _raceClock = 0.0; _sessionTime = 0.0; _raceStartTime = 0.0;
    }

    void RacingGame::resetToTrack()
    {
        if (_state != SCREEN_RACE || !_physics) return;
        TrackLine& line = getTrackLine();
        TrackLine::Location loc = line.locate(_playerWorldPos.x(), _playerWorldPos.y(), _playerLoc.index);
        int idx = std::max(0, std::min(line.count() - 1, loc.index));
        TrackPose pose = line.sample(line.distances()[idx], 0.0f);
        osg::Matrix start = makeChassisMatrix(pose, kChassisCenterZ);
        buildPhysicsWorld(start);
        _playerWorldPos = pose.pos; _playerHeading = pose.heading; _playerSpeed = 0.0f;
        _playerLoc = line.locate(pose.pos.x(), pose.pos.y()); _playerLoc.lateral = 0.0f;
        _prevPlayerPos.set(pose.pos.x(), pose.pos.y());
        _playerSteer = 0.0f; _wrongWay = false; _wrongWayTime = 0.0f;
        showToast("Back on track", 0, 1.2);
    }

    double RacingGame::currentLapTime() const
    {
        if (!_timing.hasLeftFinishLine) return 0.0;
        if (_raceFinished) return _timing.lastLapTime;
        return std::max(0.0, _sessionTime - _timing.lastFinishTime);
    }

    int RacingGame::currentLapNumber() const
    { return std::max(1, std::min(_options.laps, _timing.lapCount)); }

    float RacingGame::playerRpmPct() const
    {
        static const float gearMax[8] = { 0.30f, 0.52f, 0.68f, 1.00f, 1.42f, 1.90f, 2.50f, 3.6f };
        float gmax = (_gear >= 1 && _gear <= 8) ? gearMax[_gear - 1] : 0.25f;
        float internal = std::fabs(_playerSpeed) / 60.0f;
        return std::max(0.0f, std::min(1.0f, internal / std::max(0.01f, gmax)));
    }

    float RacingGame::tyreWearPct() const
    { return std::max(0.0f, std::min(1.0f, 1.0f - _tyreWear)); }

    std::string RacingGame::gapAheadText() const
    {
        if (_options.mode != MODE_RACE || _qualifying || _rivals.empty()) return "";
        struct E { bool me; std::string name; float progress; };
        std::vector<E> list;
        for (size_t i = 0; i < _rivals.size(); ++i) { E e; e.me = false; e.name = _rivals[i].name; e.progress = _rivals[i].progress; list.push_back(e); }
        E me; me.me = true; me.name = "YOU"; me.progress = _playerProgress; list.push_back(me);
        std::sort(list.begin(), list.end(), [](const E& a, const E& b) { return a.progress > b.progress; });
        int pi = 0; for (size_t i = 0; i < list.size(); ++i) if (list[i].me) pi = (int)i;
        if (pi <= 0) return list[1].name + " +" + std::to_string(std::max(0.0f, 12.0f)) + "";
        if (pi >= (int)list.size() - 1) return list[pi - 1].name + " behind";
        float gapDist = std::fabs(list[pi - 1].progress - list[pi].progress);
        float gapSec = gapDist / std::max(20.0f, std::fabs(_playerSpeed));
        std::ostringstream oss; oss << list[pi - 1].name << " +" << std::fixed << std::setprecision(1) << gapSec << "s";
        return oss.str();
    }

    int RacingGame::playerLateralSide() const
    {
        if (_playerLoc.lateral < -2.0f) return -1;
        if (_playerLoc.lateral > 2.0f) return 1;
        return 0;
    }

    void RacingGame::updateCamera(double dt, osg::Camera* cam, int width, int height)
    {
        if (!cam) return;
        TrackLine& line = getTrackLine();
        osg::Vec3 eye, look; float fov = 62.0f;

        if (_state == SCREEN_LOADING)
        {
            eye.set(1908.6f, -1844.2f, 15.0f); look.set(2200.0f, -1850.0f, -250.0f); fov = 65.0f;
        }
        else if (_state == SCREEN_START)
        {
            int shot = ((int)(_menuTime / 7.0f)) % 3;
            if (!_rivals.empty())
            {
                const RivalState& t = _rivals[1 % _rivals.size()];
                TrackPose pose = line.sample(t.progress, t.lateral);
                float heading = pose.heading;
                float a = heading + 2.35f + _menuTime * 0.045f;
                float radius = (shot == 0) ? 36.0f : ((shot == 1) ? 28.0f : 44.0f);
                float height = (shot == 0) ? 18.0f : ((shot == 1) ? 11.0f : 26.0f);
                eye.set(pose.pos.x() + std::sin(a) * radius, pose.pos.y() + std::cos(a) * radius, pose.pos.z() + height);
                look.set(pose.pos.x() + std::cos(heading) * 12.0f, pose.pos.y() + std::sin(heading) * 12.0f, pose.pos.z() + 1.5f);
                fov = 42.0f;
            }
            else { eye.set(1908.0f, -1844.0f, -220.0f); look.set(2200.0f, -1844.0f, -250.0f); }
            if (shot != _menuShot) _menuShot = shot;
            _camPos = eye; _camLook = look; _camFov = fov; _camInitialized = true;
        }
        else if (_state == SCREEN_GARAGE)
        {
            osg::Vec3 car = _playerWorldPos + osg::Vec3(0.0f, 0.0f, 1.05f);
            float r = 16.5f;
            eye.set(car.x() + std::sin(_garageAngle) * r, car.y() + std::cos(_garageAngle) * r, car.z() + 3.6f);
            look.set(car.x(), car.y(), car.z() + 0.4f);
            fov = 36.0f;
            _camPos = eye; _camLook = look; _camFov = fov; _camInitialized = true;
        }
        else // RACE / RESULT
        {
            osg::Matrix cm = interpolatedCarMatrix();
            osg::Vec3 pos = cm.getTrans();
            osg::Vec3 fwd = cm.getRotate() * osg::Vec3(1.0f, 0.0f, 0.0f);
            fwd.z() = 0.0f; if (fwd.length2() < 1e-6f) fwd.set(1.0f, 0.0f, 0.0f);
            fwd.normalize();
            float speedRatio = std::min(1.0f, std::fabs(_playerSpeed) / 190.0f);
            if (_cameraMode == 2)
            {
                eye = pos + fwd * 0.4f + osg::Vec3(0.0f, 0.0f, 0.95f);
                look = eye + fwd * 40.0f + osg::Vec3(0.0f, 0.0f, -2.0f);
                fov = 72.0f + speedRatio * 8.0f;
                _camPos = eye; _camLook = look; _camFov = fov; _camInitialized = true;
            }
            else
            {
                float far = (_cameraMode == 1) ? 1.0f : 0.0f;
                float backDist = 13.5f + speedRatio * 5.5f + far * 9.0f;
                float heightOffset = 6.1f + far * 3.0f;
                osg::Vec3 ideal = pos - fwd * backDist + osg::Vec3(0.0f, 0.0f, heightOffset);
                ideal.z() = std::max(ideal.z(), pos.z() + 2.2f);
                osg::Vec3 desiredLook = pos + fwd * (50.0f + speedRatio * 45.0f) * (1.0f - speedRatio * 0.5f);
                desiredLook.z() = std::max(desiredLook.z(), pos.z() + 0.8f);
                if (!_camInitialized) { _camPos = ideal; _camLook = desiredLook; _camInitialized = true; }
                float lerp = 1.0f - std::exp(-(float)dt * (6.0f + speedRatio * 9.0f));
                float lookLerp = 1.0f - std::exp(-(float)dt * 9.0f);
                _camPos += (ideal - _camPos) * lerp;
                _camLook += (desiredLook - _camLook) * lookLerp;
                eye = _camPos; look = _camLook;
                fov = 62.0f + speedRatio * 13.0f + (_ersBoost ? 4.0f : 0.0f);
                _camFov = fov;
            }
        }

        osg::Vec3 up = osg::Vec3(0.0f, 0.0f, 1.0f);
        cam->setViewMatrixAsLookAt(eye, look, up);
        double aspect = (height > 0) ? ((double)width / (double)height) : 1.777;
        cam->setProjectionMatrixAsPerspective(_camFov, aspect, 1.0f, 40000.0);
        cam->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
    }

    const char* RacingGame::levelName(int level)
    { return level == 0 ? "Easy" : (level == 2 ? "Hard" : "Normal"); }
}
