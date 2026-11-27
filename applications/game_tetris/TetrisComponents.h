#ifndef GAME_TETRIS_COMPONENTS_H
#define GAME_TETRIS_COMPONENTS_H

#include <EnttBridge.h>
#include <vector>

namespace game
{
    static const int BOARD_WIDTH = 6;
    static const int BOARD_DEPTH = 6;
    static const int BOARD_HEIGHT = 12;

    /** The seven shapes of the original web game, with their original colors */
    enum PieceType
    {
        PT_OrangeRicky = 0, PT_BlueRicky, PT_ClevelandZ, PT_RhodeIslandZ,
        PT_Hero, PT_Teewee, PT_Smashboy, PT_Count
    };

    struct Cell { int x, y, z; };

    struct PieceShape
    {
        const char* name;
        osg::Vec4 color;
        std::vector<Cell> offsets;
    };

    /** Piece definitions (mirrors src/components/Tetrimino.tsx of the web game) */
    inline const std::vector<PieceShape>& pieceShapes()
    {
        static const std::vector<PieceShape> s_shapes =
        {
            { "OrangeRicky", osg::Vec4(1.00f, 0.584f, 0.384f, 1.0f),
              { {1,0,0}, {0,-1,0}, {1,-1,0}, {-1,-1,0} } },
            { "BlueRicky", osg::Vec4(0.369f, 0.682f, 1.00f, 1.0f),
              { {-1,0,0}, {0,-1,0}, {1,-1,0}, {-1,-1,0} } },
            { "ClevelandZ", osg::Vec4(1.00f, 0.514f, 0.596f, 1.0f),
              { {0,0,0}, {1,0,0}, {0,-1,0}, {-1,-1,0} } },
            { "RhodeIslandZ", osg::Vec4(0.475f, 0.867f, 0.325f, 1.0f),
              { {0,0,0}, {-1,0,0}, {0,-1,0}, {1,-1,0} } },
            { "Hero", osg::Vec4(0.247f, 0.863f, 0.835f, 1.0f),
              { {0,0,0}, {-1,0,0}, {1,0,0}, {2,0,0} } },
            { "Teewee", osg::Vec4(0.510f, 0.512f, 1.00f, 1.0f),
              { {0,0,0}, {0,-1,0}, {-1,-1,0}, {1,-1,0} } },
            { "Smashboy", osg::Vec4(1.00f, 1.00f, 0.302f, 1.0f),
              { {0,0,0}, {1,0,0}, {0,-1,0}, {1,-1,0} } },
        };
        return s_shapes;
    }

    /** Every cube on the board is an entity with this component */
    struct BlockComponent
    {
        Cell cell;              // integer grid coordinates
        PieceType type;
        bool active;            // true while the piece is still falling
        bool pendingRemoval;    // set by the line-clear system

        BlockComponent() : cell{0,0,0}, type(PT_Hero), active(true), pendingRemoval(false) {}
        BlockComponent(const Cell& c, PieceType t, bool a)
          : cell(c), type(t), active(a), pendingRemoval(false) {}
    };

    /** Tag for the four cells belonging to the currently falling piece */
    struct ActivePieceComponent
    {
        PieceType type;
        ActivePieceComponent(PieceType t = PT_Hero) : type(t) {}
    };

    /** Rotate offsets about the origin; axis 0/1/2 = X/Y/Z, as Q/E/R in the web game */
    inline std::vector<Cell> rotateCells(const std::vector<Cell>& cells, int axis)
    {
        std::vector<Cell> out;
        for (size_t i = 0; i < cells.size(); ++i)
        {
            Cell c = cells[i];
            if (axis == 0) { int y = c.y; c.y = -c.z; c.z = y; }
            else if (axis == 1) { int x = c.x; c.x = c.z; c.z = -x; }
            else { int x = c.x; c.x = -c.y; c.y = x; }
            out.push_back(c);
        }
        int minX = 0, minY = 0, minZ = 0;
        for (size_t i = 0; i < out.size(); ++i)
        {
            if (out[i].x < minX) minX = out[i].x;
            if (out[i].y < minY) minY = out[i].y;
            if (out[i].z < minZ) minZ = out[i].z;
        }
        for (size_t i = 0; i < out.size(); ++i)
        {
            out[i].x -= minX; out[i].y -= minY; out[i].z -= minZ;
        }
        return out;
    }
}

#endif
