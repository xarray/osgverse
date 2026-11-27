#ifndef GAME_TETRIS_SCENE_H
#define GAME_TETRIS_SCENE_H

#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/Vec4>

namespace game
{
    /** Three-sided grid (floor, left and back walls) matching the web game */
    extern osg::Group* createBoard();

    /** One cube plus its dark wireframe edges; the returned transform is the
        node stored in osgVerse::SceneNodeComponent for the cell entity */
    extern osg::MatrixTransform* createBlockNode(const osg::Vec4& color);
}

#endif
