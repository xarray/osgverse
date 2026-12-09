#ifndef VALDRADA_ELEVATED_H
#define VALDRADA_ELEVATED_H

#include <osg/Group>
#include <string>

/** Build the EL14 elevated railway from client/public/data/elevated.json.
    Set withArch=false to skip the hand-authored 125th St Manhattan Valley
    arch/platform detail for A/B comparisons. chunkedLod=false restores the
    original single full-detail mesh (--no-elevated-lod). */
osg::Group* createValdradaElevated(const std::string& elevatedFile,
                                   bool withArch = true, bool chunkedLod = true);

#endif
