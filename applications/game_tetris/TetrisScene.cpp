#include "TetrisScene.h"
#include "TetrisComponents.h"
#include <modeling/Utilities.h>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/PrimitiveSet>
#include <osg/ShapeDrawable>

osg::Group* game::createBoard()
{
    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
    float x0 = -BOARD_WIDTH * 0.5f, x1 = BOARD_WIDTH * 0.5f;
    float z0 = -BOARD_DEPTH * 0.5f, z1 = BOARD_DEPTH * 0.5f;
    float h = (float)BOARD_HEIGHT;

    for (int i = 0; i <= BOARD_WIDTH; ++i)
    {
        float x = x0 + (float)i;
        va->push_back(osg::Vec3(x, 0.0f, z0)); va->push_back(osg::Vec3(x, 0.0f, z1));
        va->push_back(osg::Vec3(x, 0.0f, z0)); va->push_back(osg::Vec3(x, h, z0));
    }
    for (int i = 0; i <= BOARD_DEPTH; ++i)
    {
        float z = z0 + (float)i;
        va->push_back(osg::Vec3(x0, 0.0f, z)); va->push_back(osg::Vec3(x1, 0.0f, z));
        va->push_back(osg::Vec3(x0, 0.0f, z)); va->push_back(osg::Vec3(x0, h, z));
    }

    osg::ref_ptr<osg::Geometry> grid = osgVerse::createGeometry(
        va.get(), NULL, osg::Vec4(0.52f, 0.53f, 0.58f, 1.0f),
        new osg::DrawArrays(GL_LINES, 0, (GLsizei)va->size()));
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(grid.get());

    osg::Group* board = new osg::Group;
    board->setName("TetrisBoard");
    board->addChild(geode.get());
    return board;
}

osg::MatrixTransform* game::createBlockNode(const osg::Vec4& color)
{
    osg::ref_ptr<osg::ShapeDrawable> sd = new osg::ShapeDrawable(
        new osg::Box(osg::Vec3(), 0.94f, 0.94f, 0.94f));
    sd->setColor(color);

    static const float c[8][3] =
    {
        {-0.47f,-0.47f,-0.47f}, {0.47f,-0.47f,-0.47f},
        {0.47f,0.47f,-0.47f}, {-0.47f,0.47f,-0.47f},
        {-0.47f,-0.47f,0.47f}, {0.47f,-0.47f,0.47f},
        {0.47f,0.47f,0.47f}, {-0.47f,0.47f,0.47f},
    };
    static const int edges[12][2] =
    {
        {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4}, {0,4},{1,5},{2,6},{3,7}
    };
    osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
    for (int i = 0; i < 12; ++i)
    {
        va->push_back(osg::Vec3(c[edges[i][0]][0], c[edges[i][0]][1], c[edges[i][0]][2]));
        va->push_back(osg::Vec3(c[edges[i][1]][0], c[edges[i][1]][1], c[edges[i][1]][2]));
    }
    osg::ref_ptr<osg::Geometry> wire = osgVerse::createGeometry(
        va.get(), NULL, osg::Vec4(0.05f, 0.05f, 0.07f, 1.0f),
        new osg::DrawArrays(GL_LINES, 0, (GLsizei)va->size()));

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(sd.get());
    geode->addDrawable(wire.get());
    osg::MatrixTransform* mt = new osg::MatrixTransform;
    mt->addChild(geode.get());
    return mt;
}
