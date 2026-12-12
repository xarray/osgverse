/* verse_test_utils.h -- shared conventions for the headless tests registered in CTest.

   Every test that ctest runs should:
     - accept "--out <dir>" and write its artifacts there (default: $VERSE_TEST_OUT_DIR or
       ./verse_test_out/<name>, both set up by ADD_VERSE_TEST in tests/CMakeLists.txt),
     - accept "--data <dir>" and read managed fixtures from there (default: $VERSE_TEST_DATA_DIR,
       which ADD_VERSE_TEST points at <source>/tests/data),
     - print one machine readable summary line and return 0/1 accordingly:
           RESULT <name> PASS <checks>
           RESULT <name> FAIL <checks> <failures>
     - return 77 (kSkipReturnCode) when an optional fixture or feature is missing; CTest turns that
       into a "Skipped" result instead of a failure (property SKIP_RETURN_CODE).

   This header is header-only on purpose: linking another library just for assertions would be a
   build system change nobody asked for. */

#ifndef OSGVERSE_TESTS_VERSE_TEST_UTILS_H
#define OSGVERSE_TESTS_VERSE_TEST_UTILS_H

#include <osg/ArgumentParser>
#include <osgDB/FileUtils>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace verse_test
{
    static const int kSkipReturnCode = 77;

    inline std::string envString(const char* name)
    {
        const char* value = std::getenv(name);
        return value ? std::string(value) : std::string();
    }

    /** osgDB::makeDirectory() only creates one level, so walk the path components */
    inline bool makeDirectories(const std::string& path)
    {
        if (path.empty() || osgDB::fileExists(path)) return true;
        std::string current;
        for (size_t i = 0; i < path.size(); ++i)
        {
            char c = path[i];
            bool separator = (c == '/' || c == '\\');
            if (separator && !current.empty() && current[current.size() - 1] != ':')
            {
                if (!osgDB::fileExists(current)) osgDB::makeDirectory(current);
            }
            current += c;
        }
        if (!osgDB::fileExists(current)) osgDB::makeDirectory(current);
        return osgDB::fileExists(path);
    }

    inline bool readFile(const std::string& file, std::string& content)
    {
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in.is_open()) return false;
        std::ostringstream buffer; buffer << in.rdbuf();
        content = buffer.str();
        return true;
    }

    /** Per-test context: paths, assertions and the summary line */
    class Context
    {
    public:
        explicit Context(const std::string& testName)
        :   _name(testName), _checks(0), _failures(0), _verbose(false), _finished(false)
        {
            _outDir = envString("VERSE_TEST_OUT_DIR");
            if (_outDir.empty()) _outDir = "verse_test_out/" + _name;
            _dataDir = envString("VERSE_TEST_DATA_DIR");
        }

        /** Consume the options this header owns. Call it after osgVerse::globalInitialize() so
            that the remaining ones still reach the program. */
        void parse(osg::ArgumentParser& arguments)
        {
            std::string value;
            if (arguments.read("--out", value)) _outDir = value;
            if (arguments.read("--data", value)) _dataDir = value;
            _verbose = arguments.read("--verbose") || arguments.read("-v");
            makeDirectories(_outDir);
        }

        const std::string& name() const { return _name; }
        const std::string& outputDir() const { return _outDir; }
        const std::string& dataDir() const { return _dataDir; }

        /** Resolve a managed fixture. Returns an empty string (and records a failure) when it is
            missing, unless 'required' is false, in which case the caller decides to skip. */
        std::string fixture(const std::string& relative, bool required = true)
        {
            if (!_dataDir.empty())
            {
                std::string file = _dataDir + "/" + relative;
                if (osgDB::fileExists(file)) return file;
            }
            if (required)
            {
                check(false, "fixture exists: " + relative + " (data dir: '" +
                             (_dataDir.empty() ? std::string("<unset>") : _dataDir) +
                             "', run via ctest or pass --data)");
            }
            return std::string();
        }

        /** Path of an artifact written by the test; the directory is created on demand */
        std::string output(const std::string& file)
        {
            makeDirectories(_outDir);
            return _outDir + "/" + file;
        }

        void check(bool ok, const std::string& what)
        {
            ++_checks;
            if (!ok) ++_failures;
            std::cout << (ok ? "[ OK ] " : "[FAIL] ") << what << std::endl;
        }

        void checkEqual(int actual, int expected, const std::string& what)
        {
            std::ostringstream oss;
            oss << what << " (expected " << expected << ", got " << actual << ")";
            check(actual == expected, oss.str());
        }

        template<typename T>
        void checkEqual(const T& actual, const T& expected, const std::string& what)
        {
            bool ok = (actual == expected);
            if (!_verbose && ok) { check(true, what); return; }
            std::ostringstream oss; oss << what << " (expected '" << expected
                                        << "', got '" << actual << "')";
            check(ok, oss.str());
        }

        void note(const std::string& text)
        {
            std::cout << "[INFO] " << text << std::endl;
        }

        int failures() const { return _failures; }

        /** Print the summary line and return the process exit code */
        int finish()
        {
            if (_finished) return _failures > 0 ? 1 : 0;
            _finished = true;
            if (_failures > 0)
                std::cout << "RESULT " << _name << " FAIL " << _checks << " " << _failures
                          << std::endl;
            else
                std::cout << "RESULT " << _name << " PASS " << _checks << std::endl;
            return _failures > 0 ? 1 : 0;
        }

        /** Report a missing optional dependency/fixture; CTest marks the case as skipped */
        int skip(const std::string& reason)
        {
            std::cout << "SKIP " << _name << ": " << reason << std::endl;
            _finished = true;
            return kSkipReturnCode;
        }

    protected:
        std::string _name, _outDir, _dataDir;
        int _checks, _failures;
        bool _verbose, _finished;
    };
}

#endif
