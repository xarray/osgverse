/* agent_utilities_test.cpp -- regression test for the agent (AI automation) helpers in
   pipeline/UtilitiesAgent.cpp: option parsing, viewer wiring, run state, exit code and JSON
   report. It needs no GL context (the view is never realized), so it runs in CTest (label: smoke)
   and protects exactly the part a CI job or an AI agent depends on: commands are consumed, the
   camera ends up where it was asked for, and failures become a non-zero exit code instead of a
   silently missing screenshot. */
#include <osg/io_utils>
#include <osg/Camera>
#include <osg/Viewport>
#include <osgViewer/View>
#include <osgDB/FileUtils>
#include <iostream>
#include <string>
#include <vector>

#include <readerwriter/Utilities.h>
#include <pipeline/Utilities.h>

static std::string readText(const std::string& file)
{
    std::string text;
    osgVerse::Test::readFile(file, text);
    return text;
}

static bool contains(const std::string& text, const std::string& what)
{ return text.find(what) != std::string::npos; }

static void testMultiShotParsing(osgVerse::Test::Context& ctx)
{
    const char* rawArgs[] = { "agent_test", "--agent", "--agent-frames", "5", "--agent-output",
        "out/shot", "--agent-keys", "c,99", "--agent-size", "320", "240", "--agent-eye", "1", "2",
        "3", "--agent-center", "0", "0", "0", "--agent-timeout", "7", "--agent-report",
        "out/report.json", "--agent-shots", "10:c;20" };
    int count = (int)(sizeof(rawArgs) / sizeof(rawArgs[0]));
    std::vector<char*> argv(count);
    for (int i = 0; i < count; ++i) argv[i] = const_cast<char*>(rawArgs[i]);

    osg::ArgumentParser arguments(&count, argv.data());
    osgVerse::AgentOptions options = osgVerse::parseAgentOptions(arguments);

    ctx.check(options.enabled, "multi-shot: --agent enables the mode");
    ctx.check(options.shots.size() == 2, "multi-shot: two capture points parsed");
    if (options.shots.size() == 2)
    {
        ctx.checkEqual(options.shots[0].frame, 10, "multi-shot: first frame index");
        ctx.checkEqual((int)options.shots[0].keys.size(), 1, "multi-shot: first shot key count");
        ctx.check(options.shots[0].keys.size() == 1 && options.shots[0].keys[0] == 'c',
                  "multi-shot: first shot presses 'c'");
        ctx.check(options.shots[1].name == "shot2", "multi-shot: second shot gets a file name");
        ctx.checkEqual(options.shots[1].frame, 20, "multi-shot: second frame index");
    }
    ctx.checkEqual(options.width, 320, "multi-shot: window width");
    ctx.checkEqual(options.height, 240, "multi-shot: window height");
    ctx.checkEqual(options.timeoutSeconds, 7, "multi-shot: timeout is parsed");
    ctx.check(options.report == "out/report.json", "multi-shot: report path is parsed");
    ctx.check(options.hasEye && options.eye.x() == 1.0f && options.eye.y() == 2.0f &&
              options.eye.z() == 3.0f, "multi-shot: eye position is parsed");
    ctx.check(options.frames >= 24, "multi-shot: frame budget covers the last shot");

    // Everything must be consumed, otherwise "--agent-*" values leak into readNodeFiles()
    ctx.check(arguments.argc() == 1, "multi-shot: every agent option is consumed");
}

static void testClassicParsing(osgVerse::Test::Context& ctx)
{
    const char* rawArgs[] = { "agent_test", "--ai", "--agent-frames", "5",
                              "--agent-keys", "c,s" };
    int count = (int)(sizeof(rawArgs) / sizeof(rawArgs[0]));
    std::vector<char*> argv(count);
    for (int i = 0; i < count; ++i) argv[i] = const_cast<char*>(rawArgs[i]);

    osg::ArgumentParser arguments(&count, argv.data());
    osgVerse::AgentOptions options = osgVerse::parseAgentOptions(arguments);
    ctx.check(options.enabled, "classic: --ai enables the mode");
    ctx.check(options.shots.size() == 1, "classic: one implicit shot");
    if (options.shots.size() == 1)
    {
        ctx.checkEqual(options.shots[0].frame, 5, "classic: shot uses --agent-frames");
        ctx.checkEqual((int)options.shots[0].keys.size(), 2, "classic: two keys parsed");
    }
    ctx.check(arguments.argc() == 1, "classic: every agent option is consumed");
}

static void testDisabledParsing(osgVerse::Test::Context& ctx)
{
    const char* rawArgs[] = { "agent_test", "--agent-eye", "1", "1", "1" };
    int count = (int)(sizeof(rawArgs) / sizeof(rawArgs[0]));
    std::vector<char*> argv(count);
    for (int i = 0; i < count; ++i) argv[i] = const_cast<char*>(rawArgs[i]);

    osg::ArgumentParser arguments(&count, argv.data());
    osgVerse::AgentOptions options = osgVerse::parseAgentOptions(arguments);
    ctx.check(!options.enabled, "disabled: no --agent means the mode stays off");
    ctx.check(arguments.argc() == 1, "disabled: options are still consumed");
    ctx.check(osgVerse::getAgentExitCode() == 0, "disabled: exit code stays 0");
}

static void testApplyOptions(osgVerse::Test::Context& ctx)
{
    osg::ref_ptr<osgViewer::View> view = new osgViewer::View;

    osgVerse::AgentOptions options;
    options.enabled = true;
    options.width = 320; options.height = 240;
    options.hasEye = true;
    options.eye.set(10.0f, 20.0f, 30.0f); options.center.set(0.0f, 0.0f, 0.0f);

    bool applied = osgVerse::applyAgentOptions(view.get(), options);
    ctx.check(applied, "apply: enabled options are applied");
    ctx.check(view->getCamera() != NULL, "apply: the view has a camera");
    if (view->getCamera())
    {
        const osg::Viewport* viewport = view->getCamera()->getViewport();
        ctx.check(viewport != NULL && (int)viewport->width() == 320 &&
                  (int)viewport->height() == 240, "apply: viewport size is set");

        // A plain view has no manipulator, so the camera view matrix is set directly; read the
        // eye back through getViewMatrixAsLookAt() because the matrix translation is -R * eye
        osg::Vec3d eye, center, up;
        view->getCamera()->getViewMatrixAsLookAt(eye, center, up);
        ctx.check((eye - osg::Vec3d(10.0, 20.0, 30.0)).length() < 1e-4,
                  "apply: --agent-eye is honored exactly");
    }
    ctx.check(osgVerse::getAgentRunState().enabled, "apply: run state records the enabled mode");
    ctx.check(osgVerse::getAgentRunState().captureRequested,
              "apply: run state records the capture request");

    osgVerse::AgentOptions disabled;
    ctx.check(!osgVerse::applyAgentOptions(view.get(), disabled),
              "apply: disabled options are ignored");
}

static void testExitCodeMapping(osgVerse::Test::Context& ctx)
{
    osgVerse::AgentRunState& state = osgVerse::getAgentRunState();
    state = osgVerse::AgentRunState();

    state.enabled = true;
    state.captureDone = true; state.snapshotFiles.push_back("a.png");
    ctx.check(osgVerse::getAgentExitCode() == 0, "exit: completed capture maps to 0");

    state.failedSnapshots = 1;
    ctx.check(osgVerse::getAgentExitCode() == 1, "exit: failed snapshot maps to 1");

    state.failedSnapshots = 0; state.captureDone = false; state.snapshotFiles.clear();
    ctx.check(osgVerse::getAgentExitCode() == 1, "exit: missing capture maps to 1");

    state.timedOut = true;
    ctx.check(osgVerse::getAgentExitCode() == 2, "exit: timeout maps to 2");

    state = osgVerse::AgentRunState();
    ctx.check(osgVerse::getAgentExitCode() == 0, "exit: disabled run maps to 0");
}

static void testReport(osgVerse::Test::Context& ctx)
{
    osgVerse::AgentRunState state;
    state.enabled = true; state.captureRequested = true; state.captureDone = true;
    state.framesRendered = 64; state.seconds = 1.25;
    state.exitReason = "completed";
    state.snapshotFiles.push_back("shots/a_shot1_0000.png");
    state.snapshotFiles.push_back("shots/a_shot2_0000.png");

    // A nested path must be created on demand, the report is written where asked
    std::string file = ctx.output("nested/dir/report.json");
    bool written = osgVerse::writeAgentReport(file, state);
    ctx.check(written, "report: writeAgentReport() reports success");
    ctx.check(osgDB::fileExists(file), "report: JSON file exists");

    std::string text = readText(file);
    ctx.check(contains(text, "\"exitReason\": \"completed\""), "report: exit reason is recorded");
    ctx.check(contains(text, "\"succeeded\": true"), "report: success flag is recorded");
    ctx.check(contains(text, "\"framesRendered\": 64"), "report: frame count is recorded");
    ctx.check(contains(text, "a_shot2_0000.png"), "report: every snapshot is listed");
    ctx.check(contains(text, "\"seconds\": 1.250"), "report: elapsed seconds are recorded");

    ctx.check(!osgVerse::writeAgentReport("", state), "report: empty path is rejected");
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osgVerse::Test::Context ctx("agent_utilities");
    ctx.parse(arguments);

    ctx.note("artifacts: " + ctx.outputDir());
    testMultiShotParsing(ctx);
    testClassicParsing(ctx);
    testDisabledParsing(ctx);
    testApplyOptions(ctx);
    testExitCodeMapping(ctx);
    testReport(ctx);

    std::cout << (ctx.failures() == 0 ? "All agent utility checks passed.\n"
                                      : "Some agent utility checks failed.\n");
    return ctx.finish();
}
