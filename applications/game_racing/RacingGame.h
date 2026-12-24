#ifndef GAME_RACING_GAME_H
#define GAME_RACING_GAME_H

#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/Texture2D>
#include <osg/Vec2>
#include <osg/Vec3>
#include <osg/Vec4>
#include <osgText/Text>
#include <string>
#include <vector>
#include <memory>
#include <map>
#include "RacingTrack.h"

namespace osgVerse { class PhysicsEngine; }

namespace racing
{
    enum ScreenState { SCREEN_LOADING, SCREEN_START, SCREEN_GARAGE, SCREEN_RACE, SCREEN_RESULT };
    enum ResultType { RESULT_QUALI, RESULT_RACE, RESULT_TIME };
    enum RaceMode { MODE_RACE = 0, MODE_TIME = 1 };
    enum TyreCompound { TYRE_SOFT = 0, TYRE_MEDIUM = 1, TYRE_HARD = 2 };

    struct VehicleSpec
    {
        std::string id, displayName, modelFile, aiModelFile, traitName, traitText;
        float cornering, topSpeedKmh, accelMultiplier;
        float raceCornering, raceTopKmh, raceAccelMultiplier;
        float shove, hold, drain, refill, tow; bool bump;
        osg::Vec4 color;
    };
    const std::vector<VehicleSpec>& getVehicleSpecs();

    struct RaceInput
    {
        bool throttle, brake, steerLeft, steerRight, ers, handbrake;
        float steer;   // optional analog steering, -1 (left) .. +1 (right); overrides the key flags
        RaceInput() : throttle(false), brake(false), steerLeft(false), steerRight(false),
                      ers(false), handbrake(false), steer(0.0f) {}
    };

    struct RaceOptions
    {
        int mode;      // MODE_RACE / MODE_TIME
        int level;     // 0 easy, 1 normal, 2 hard
        int laps;      // 1/3/5
        bool quali;
        int tyre;      // TYRE_SOFT/MEDIUM/HARD
        bool manualGear;
        bool racingLine;
        int steer;     // 0 low, 1 normal, 2 high
        RaceOptions() : mode(MODE_RACE), level(1), laps(3), quali(true), tyre(TYRE_MEDIUM),
                        manualGear(false), racingLine(true), steer(1) {}
    };

    struct RivalState
    {
        std::string name;
        int modelIndex;
        float topSpeed, accel, corner, skill;
        float attack, defend, errors;
        std::vector<float> profile;
        float progress, lateral, targetLateral, speed, reaction;
        double finishTime;
        bool finished; int gridIndex; float gapToLeader;
        RivalState() : modelIndex(0), topSpeed(179.0f), accel(42.0f), corner(0.87f), skill(1.0f),
                       attack(0.5f), defend(0.5f), errors(0.01f), progress(0.0f), lateral(0.0f),
                       targetLateral(0.0f), speed(0.0f), reaction(0.0f), finishTime(-1.0),
                       finished(false), gridIndex(0), gapToLeader(0.0f) {}
    };

    struct ToastMessage { std::string text; double startTime; double duration; int style; };

    class RacingGame
    {
    public:
        RacingGame();
        ~RacingGame();

        void setAssetDir(const std::string& dir) { _assetDir = dir; }
        const std::string& assetDir() const { return _assetDir; }
        static std::string findAssetDir(const std::string& argDir = "");

        // Scene graph roots
        osg::Group* getSceneRoot() { return _sceneRoot.get(); }
        osg::Node* getTrackNode() { return _trackRoot.get(); }
        osg::Texture2D* loadGameSkyboxTexture();

        // Loading (called once per frame by main loop while SCREEN_LOADING)
        bool isLoading() const { return _state == SCREEN_LOADING; }
        float loadingProgress() const { return _loadProgress; }
        const std::string& loadingText() const { return _loadText; }
        void loadNextStep();

        // State / options
        ScreenState state() const { return _state; }
        ResultType resultType() const { return _resultType; }
        RaceOptions& options() { return _options; }
        const RaceOptions& options() const { return _options; }
        int selectedVehicle() const { return _selectedVehicle; }
        void setSelectedVehicle(int i);
        const std::string& nickname() const { return _nickname; }
        void setNickname(const std::string& n) { _nickname = n; }
        bool paused() const { return _paused; }
        bool showHelp() const { return _showHelp; }
        void setShowHelp(bool b) { _showHelp = b; }

        // UI actions
        void enterGarage();
        void backToStart();
        void startEvent();          // garage "Start": qualifying lap or race
        void startRaceFromGrid();   // after qualifying result / restart
        void restartCurrent();
        void changeVehicle();       // from pause/result back to garage
        void togglePause();
        void retryQualifying();
        void requestQuit() { _quitRequested = true; }
        bool quitRequested() const { return _quitRequested; }

        // Game loop
        void update(double dt);
        void updateCamera(double dt, osg::Camera* mainCamera, int width, int height);
        void handleInput(const RaceInput& input) { _input = input; }
        void cycleCamera() { _cameraMode = (_cameraMode + 1) % 3; }
        void resetToTrack();
        void debugSkipLights();
        float getTime() const { return (float)_frameTime; }

        // Race telemetry / HUD accessors
        const RaceTiming& timing() const { return _timing; }
        double sessionTime() const { return _sessionTime; }
        double raceClock() const { return _raceClock; }
        double currentLapTime() const;
        int currentLapNumber() const;
        int totalLaps() const { return _options.laps; }
        bool qualifyingSession() const { return _qualifying; }
        bool lightsOut() const { return _lightsOut; }
        bool lightsActive() const { return _lightsActive; }
        int lightsStep() const { return _lightsStep; }
        void getLightsState(bool columns[5]) const;
        float playerSpeedKmh() const;
        float playerSpeed() const { return _playerSpeed; }
        int playerGear() const { return _gear; }
        float playerRpmPct() const;
        float ersCharge() const { return _ersCharge; }
        bool ersActive() const { return _ersBoost; }
        float tyreWearPct() const;
        int playerPosition() const { return _playerPosition; }
        const std::vector<RivalState>& rivals() const { return _rivals; }
        std::string gapAheadText() const;
        const std::string& toastText() const;
        float toastAlpha() const;
        int toastStyle() const { return _toastStyle; }
        bool wrongWay() const { return _wrongWay; }
        bool offTrack() const { return _offTrack; }
        int cameraMode() const { return _cameraMode; }
        int playerLateralSide() const;
        float raceProgressFraction() const;
        float speedProfileFraction() const;
        float aiDifficulty() const { return _options.level; }
        float playerLapDistance() const { return _playerProgress; }
        float trackLength() const { return getTrackLine().length(); }
        float playerBestLap() const { return (float)_timing.bestLap; }
        float playerTotalScore() const { return (float)_totalSessionTime; }
        const std::vector<std::pair<std::string, double>>& qualificationTimes() const { return _qualiTimes; }
        const std::string& resultTitle() const { return _resultTitleText; }
        const std::string& resultDesc() const { return _resultDesc; }
        struct ResultRow { bool me; std::string pos, name, time; };
        const std::vector<ResultRow>& resultRows() const { return _resultRows; }
        const std::string& resultNextLabel() const { return _resultNextLabel; }
        const std::string& gridOrderSummary() const { return _gridSummary; }
        const osg::Vec3& playerWorldPosition() const { return _playerWorldPos; }
        float playerHeading() const { return _playerHeading; }
        float playerLateral() const { return _playerLoc.lateral; }
        bool vehicleStatsApplied() const { return _options.mode == MODE_RACE; }

    protected:
        struct VehiclePhysics;
        struct RivalVisual;
        void setupMenuRivals();
        void setupRaceRivals();
        void updateMenuRivals(double dt);
        void updateRaceRivals(double dt);
        void updateRivalVisuals();
        void updatePlayerVisual();
        osg::Matrix interpolatedCarMatrix() const;
        void updateLights(double dt);
        void updateSimulation(double dt);
        void beginRaceSession(bool qualifying, bool fromLights);
        void finishQualifying(double lapTime);
        void finishRace();
        void showToast(const std::string& text, int style = 0, double duration = 2.5);
        void clearToasts();
        void buildPhysicsWorld(const osg::Matrix& startMatrix);
        void placePlayerAtStart();
        void placePlayerAtTrackLocation(const TrackLine::Location& loc);
        osg::MatrixTransform* createCarVisual(const std::string& modelFile, const osg::Vec4& colorTint,
                                              const osg::Vec3& targetSize = osg::Vec3(8.0f, 8.0f, 8.0f));
        void selectPlayerCarVisual();
        void updateResultRowsForRace();
        double simulateAILapTime(const std::vector<float>& profile, float top, float accel) const;
        static const char* levelName(int level);

        std::string _assetDir, _loadText;
        float _loadProgress;
        int _loadStep;
        osg::ref_ptr<osg::Group> _sceneRoot;
        osg::ref_ptr<osg::MatrixTransform> _trackRoot;
        osg::ref_ptr<osg::MatrixTransform> _playerMount;
        std::vector<osg::ref_ptr<osg::MatrixTransform>> _playerCarVisuals;
        std::vector<osg::ref_ptr<osg::MatrixTransform>> _aiCarVisuals;
        std::vector<osg::ref_ptr<osg::MatrixTransform>> _rivalMounts;
        std::vector<std::pair<osg::ref_ptr<osg::Group>, int>> _rivalModelOwners;
        std::map<std::string, osg::ref_ptr<osg::MatrixTransform>> _carVisualBySpec;
        std::map<std::string, osg::ref_ptr<osg::MatrixTransform>> _aiVisualByIndex;
        osg::ref_ptr<osg::Node> _groundNode, _obstacleNode;
        osg::ref_ptr<osg::Texture2D> _skyboxTexture;
        osg::ref_ptr<osg::Group> _trackCollisionRoot;

        ScreenState _state;
        ResultType _resultType;
        RaceOptions _options;
        int _selectedVehicle;
        std::string _nickname;
        bool _paused, _showHelp, _quitRequested;
        double _frameTime;

        // Loading step count
        int _totalSteps;

        // Physics and player
        osg::ref_ptr<osgVerse::PhysicsEngine> _physics;
        std::unique_ptr<VehiclePhysics> _vehicle;
        osg::Matrix _prevCarMatrix, _currCarMatrix;
        bool _hasCarState;
        float _interpAlpha;
        TrackLine::Location _playerLoc;
        osg::Vec2 _prevPlayerPos;
        osg::Vec3 _playerWorldPos;
        float _playerHeading;
        float _playerProgress;
        float _playerSpeed;       // world units per second
        float _playerSteer;       // smoothed -1..1
        float _playerThrottle, _playerBrake;
        RaceInput _input;
        int _playerPosition;
        int _gear;
        float _ersCharge;
        bool _ersBoost;
        float _tyreWear;
        int _cameraMode;
        int _playerLateralSide_;
        float _wrongWayTime; bool _wrongWay; bool _offTrack;
        double _driftTimer;

        // AI racers
        std::vector<RivalState> _rivals;
        std::vector<std::string> _rivalNames;
        float _menuTime;
        int _menuShot;
        osg::Vec2 _menuPost;
        float _garageAngle;
        std::vector<std::string> _grid;
        std::vector<std::pair<std::string, double>> _qualiTimes;
        std::string _gridSummary;

        // Race timing/state
        RaceTiming _timing;
        bool _qualifying, _raceFinished;
        double _raceClock, _sessionTime, _totalSessionTime;
        double _lightsTime;
        int _lightsStep;
        double _lightsAt[6];
        bool _lightsActive, _lightsOut, _lightsOutRung;
        double _simAccumulator;
        double _reactionTimer;
        double _lastWrongWayToast;
        double _raceStartTime;

        // Result modal data
        std::string _resultTitleText, _resultDesc, _resultNextLabel;
        std::vector<ResultRow> _resultRows;

        // Toast
        std::vector<ToastMessage> _toasts;
        mutable std::string _toastText;
        mutable int _toastStyle;

        // Camera
        osg::Vec3 _camPos, _camLook;
        float _camFov;
        bool _camInitialized;
        float _playerLapStartS;
        float _playerLastProgress;
    };
}

#endif
