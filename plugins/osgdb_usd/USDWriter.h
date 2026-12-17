#ifndef OSGVERSE_USDWRITER_H
#define OSGVERSE_USDWRITER_H

#include <osg/Node>
#include <osgDB/Options>
#include <iosfwd>
#include <string>

namespace osgVerse
{
    /** Write an OSG scene graph to USDA / USDC / USDZ using nanousd.
        Extension .usda/.usdc/.usdz selects the format; .usd defaults to USDA text unless
        option Mode=binary (or usdc/crate) is given. */
    bool saveUSD(const osg::Node& node, const std::string& file,
                 const osgDB::Options* options = NULL);

    /** Stream write (USDA text only). */
    bool saveUSD(std::ostream& out, const osg::Node& node, const std::string& file,
                 const osgDB::Options* options = NULL);
}

#endif
