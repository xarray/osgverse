#include "TetrisGame.h"
#include "TetrisScene.h"
#include <cstdlib>
#include <ctime>

using namespace game;
using osgVerse::TransformComponent;

namespace
{
    PieceType randomType() { return (PieceType)(std::rand() % PT_Count); }
}

TetrisGame::TetrisGame(osgVerse::EnttWorld& world, osg::Group* boardRoot)
  : _world(world), _boardRoot(boardRoot), _base{0,0,0},
    _current(PT_Hero), _next(randomType()), _score(0), _highScore(0),
    _elapsed(0.0), _paused(false), _gameOver(false), _started(false)
{
    std::srand((unsigned int)std::time(NULL));
    for (int y = 0; y < BOARD_HEIGHT; ++y)
        for (int z = 0; z < BOARD_DEPTH; ++z)
            for (int x = 0; x < BOARD_WIDTH; ++x) _grid[y][z][x] = entt::null;
}

osg::Vec3 TetrisGame::worldPosition(const Cell& c) const
{
    return osg::Vec3((float)c.x - BOARD_WIDTH * 0.5f + 0.5f, (float)c.y + 0.5f,
                     (float)c.z - BOARD_DEPTH * 0.5f + 0.5f);
}

TetrisGame::Entity TetrisGame::createBlock(const Cell& c, PieceType type, bool active)
{
    osg::MatrixTransform* node = createBlockNode(pieceShapes()[type].color);
    Entity e = _world.addSceneNode(node);
    _world.add<BlockComponent>(e, c, type, active);
    _world.add<TransformComponent>(e, worldPosition(c));
    if (active) _world.add<ActivePieceComponent>(e, type);
    return e;
}

void TetrisGame::removeBlock(Entity e)
{
    for (int y = 0; y < BOARD_HEIGHT; ++y)
        for (int z = 0; z < BOARD_DEPTH; ++z)
            for (int x = 0; x < BOARD_WIDTH; ++x)
                if (_grid[y][z][x] == e) _grid[y][z][x] = entt::null;
    _world.destroy(e);
}

void TetrisGame::start()
{
    auto blocks = _world.view<BlockComponent>();
    std::vector<Entity> old(blocks.begin(), blocks.end());
    for (size_t i = 0; i < old.size(); ++i) _world.destroy(old[i]);

    for (int y = 0; y < BOARD_HEIGHT; ++y)
        for (int z = 0; z < BOARD_DEPTH; ++z)
            for (int x = 0; x < BOARD_WIDTH; ++x) _grid[y][z][x] = entt::null;

    _score = 0; _elapsed = 0.0; _paused = false; _gameOver = false; _started = true;
    spawn();
}

bool TetrisGame::fits(const std::vector<Cell>& cells) const
{
    for (size_t i = 0; i < cells.size(); ++i)
    {
        const Cell& c = cells[i];
        if (c.x < 0 || c.x >= BOARD_WIDTH || c.z < 0 || c.z >= BOARD_DEPTH ||
            c.y < 0 || c.y >= BOARD_HEIGHT) return false;
        if (_grid[c.y][c.z][c.x] != entt::null) return false;
    }
    return true;
}

std::vector<Cell> TetrisGame::activeCells() const
{
    std::vector<Cell> result;
    auto view = _world.registry().view<BlockComponent, ActivePieceComponent>();
    for (auto e : view)
    {
        const BlockComponent* b = _world.registry().try_get<BlockComponent>(e);
        if (b) result.push_back(b->cell);
    }
    return result;
}

void TetrisGame::spawn()
{
    _current = _next;
    _next = randomType();
    const PieceShape& shape = pieceShapes()[_current];
    _offsets = shape.offsets;

    int minX = 0, maxX = 0, minZ = 0, maxZ = 0, maxY = 0;
    for (size_t i = 0; i < _offsets.size(); ++i)
    {
        const Cell& c = _offsets[i];
        if (c.x < minX) minX = c.x; if (c.x > maxX) maxX = c.x;
        if (c.z < minZ) minZ = c.z; if (c.z > maxZ) maxZ = c.z;
        if (c.y > maxY) maxY = c.y;
    }

    std::vector<Cell> cells;
    for (int attempt = 0; attempt < 64; ++attempt)
    {
        _base = Cell{ std::rand() % (BOARD_WIDTH - maxX + minX) - minX,
                      BOARD_HEIGHT - 1 - maxY,
                      std::rand() % (BOARD_DEPTH - maxZ + minZ) - minZ };
        cells.clear();
        for (size_t i = 0; i < _offsets.size(); ++i)
            cells.push_back(Cell{ _base.x + _offsets[i].x, _base.y + _offsets[i].y,
                                  _base.z + _offsets[i].z });
        if (fits(cells)) break;
    }

    if (!fits(cells)) { _gameOver = true; return; }
    for (size_t i = 0; i < cells.size(); ++i) createBlock(cells[i], _current, true);
}

void TetrisGame::move(int dx, int dz)
{
    if (!_started || _paused || _gameOver) return;
    std::vector<Cell> cells = activeCells();
    for (size_t i = 0; i < cells.size(); ++i) { cells[i].x += dx; cells[i].z += dz; }
    if (!fits(cells)) return;

    auto view = _world.registry().view<BlockComponent, ActivePieceComponent>();
    for (auto e : view)
    {
        BlockComponent* b = _world.registry().try_get<BlockComponent>(e);
        if (b) { b->cell.x += dx; b->cell.z += dz; }
    }
    refreshTransforms();
}

void TetrisGame::rotate(int axis)
{
    if (!_started || _paused || _gameOver) return;
    std::vector<Cell> relative = activeCells();
    for (size_t i = 0; i < relative.size(); ++i)
    {
        relative[i].x -= _base.x; relative[i].y -= _base.y; relative[i].z -= _base.z;
    }
    relative = rotateCells(relative, axis);
    std::vector<Cell> cells;
    for (size_t i = 0; i < relative.size(); ++i)
        cells.push_back(Cell{ _base.x + relative[i].x, _base.y + relative[i].y,
                              _base.z + relative[i].z });
    if (!fits(cells)) return;

    auto view = _world.registry().view<BlockComponent, ActivePieceComponent>();
    size_t index = 0;
    for (auto e : view)
    {
        BlockComponent* b = _world.registry().try_get<BlockComponent>(e);
        if (b && index < cells.size()) b->cell = cells[index++];
    }
    refreshTransforms();
}

void TetrisGame::stepDown()
{
    std::vector<Cell> cells = activeCells();
    for (size_t i = 0; i < cells.size(); ++i) --cells[i].y;
    if (fits(cells))
    {
        auto view = _world.registry().view<BlockComponent, ActivePieceComponent>();
        for (auto e : view)
        {
            BlockComponent* b = _world.registry().try_get<BlockComponent>(e);
            if (b) --b->cell.y;
        }
        refreshTransforms();
    }
    else lock();
}

void TetrisGame::hardDrop()
{
    if (!_started || _paused || _gameOver) return;
    for (;;)
    {
        std::vector<Cell> cells = activeCells();
        for (size_t i = 0; i < cells.size(); ++i) --cells[i].y;
        if (fits(cells))
        {
            auto view = _world.registry().view<BlockComponent, ActivePieceComponent>();
            for (auto e : view)
            {
                BlockComponent* b = _world.registry().try_get<BlockComponent>(e);
                if (b) --b->cell.y;
            }
        }
        else { lock(); break; }
    }
}

void TetrisGame::lock()
{
    _score += 2;  // landing, same as the web game
    auto view = _world.registry().view<BlockComponent, ActivePieceComponent>();
    std::vector<Entity> locked(view.begin(), view.end());
    for (size_t i = 0; i < locked.size(); ++i)
    {
        BlockComponent* b = _world.registry().try_get<BlockComponent>(locked[i]);
        if (!b) continue;
        b->active = false;
        _grid[b->cell.y][b->cell.z][b->cell.x] = locked[i];
        _world.remove<ActivePieceComponent>(locked[i]);
    }
    clearLayers();

    for (int z = 0; z < BOARD_DEPTH && !_gameOver; ++z)
        for (int x = 0; x < BOARD_WIDTH; ++x)
            if (_grid[BOARD_HEIGHT - 1][z][x] != entt::null) _gameOver = true;

    if (!_gameOver) spawn();
    refreshTransforms();
}

void TetrisGame::clearLayers()
{
    int y = 0;
    while (y < BOARD_HEIGHT)
    {
        bool full = true;
        for (int z = 0; z < BOARD_DEPTH && full; ++z)
            for (int x = 0; x < BOARD_WIDTH; ++x)
                if (_grid[y][z][x] == entt::null) { full = false; break; }

        if (!full) { ++y; continue; }

        _score += 10;  // one cleared layer, same as the web game
        for (int z = 0; z < BOARD_DEPTH; ++z)
            for (int x = 0; x < BOARD_WIDTH; ++x) removeBlock(_grid[y][z][x]);

        for (int upper = y + 1; upper < BOARD_HEIGHT; ++upper)
        {
            for (int z = 0; z < BOARD_DEPTH; ++z)
                for (int x = 0; x < BOARD_WIDTH; ++x)
                {
                    Entity e = _grid[upper][z][x];
                    if (e == entt::null) continue;
                    BlockComponent* b = _world.registry().try_get<BlockComponent>(e);
                    TransformComponent* t = _world.registry().try_get<TransformComponent>(e);
                    if (b) --b->cell.y;
                    if (t) t->position.y() -= 1.0f;
                    _grid[upper - 1][z][x] = e;
                    _grid[upper][z][x] = entt::null;
                }
        }
        // stay at the same y: the layer above has just moved down
    }
}

void TetrisGame::refreshTransforms()
{
    auto view = _world.registry().view<BlockComponent, TransformComponent>();
    for (auto e : view)
    {
        BlockComponent* b = _world.registry().try_get<BlockComponent>(e);
        TransformComponent* t = _world.registry().try_get<TransformComponent>(e);
        if (b && t) t->position = worldPosition(b->cell);
    }
}

void TetrisGame::update(double dt)
{
    if (!_started || _paused || _gameOver) return;
    _elapsed += dt;
    while (_elapsed >= 1.0)
    {
        _elapsed -= 1.0;
        stepDown();
        if (_gameOver) break;
    }
    if (_score > _highScore) _highScore = _score;
    refreshTransforms();
}

void TetrisGame::togglePause()
{
    if (_started && !_gameOver) _paused = !_paused;
}
