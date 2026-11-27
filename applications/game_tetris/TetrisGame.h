#ifndef GAME_TETRIS_GAME_H
#define GAME_TETRIS_GAME_H

#include "TetrisComponents.h"
#include <EnttBridge.h>

namespace game
{
    /** Game rules + systems. All board state lives in EnTT components; the
        integer grid only caches entity handles for O(1) collision lookups. */
    class TetrisGame
    {
    public:
        TetrisGame(osgVerse::EnttWorld& world, osg::Group* boardRoot);

        void start();
        void update(double dt);
        void move(int dx, int dz);
        void rotate(int axis);
        void hardDrop();
        void togglePause();

        int score() const { return _score; }
        int highScore() const { return _highScore; }
        PieceType next() const { return _next; }
        bool gameOver() const { return _gameOver; }
        bool paused() const { return _paused; }
        bool started() const { return _started; }

    protected:
        typedef osgVerse::EnttWorld::Entity Entity;

        osg::Vec3 worldPosition(const Cell& c) const;
        Entity at(int x, int y, int z) const { return _grid[y][z][x]; }
        bool fits(const std::vector<Cell>& cells) const;
        std::vector<Cell> activeCells() const;

        Entity createBlock(const Cell& c, PieceType type, bool active);
        void removeBlock(Entity e);
        void spawn();
        void stepDown();
        void lock();
        void clearLayers();
        void refreshTransforms();

        osgVerse::EnttWorld& _world;
        osg::observer_ptr<osg::Group> _boardRoot;
        Entity _grid[BOARD_HEIGHT][BOARD_DEPTH][BOARD_WIDTH];
        Cell _base;
        std::vector<Cell> _offsets;
        PieceType _current, _next;
        int _score, _highScore;
        double _elapsed;
        bool _paused, _gameOver, _started;
    };
}

#endif
