#ifndef OSGVERSE_ENTT_BRIDGE_H
#define OSGVERSE_ENTT_BRIDGE_H

#include <ScriptBase.h>
#include <entt/entt.hpp>
#include <osg/MatrixTransform>
#include <osg/Node>
#include <map>
#include <string>

namespace osgVerse
{
    /** Reusable components. Game-specific components live next to their game
        (see applications/game_tetris/TetrisComponents.h) and follow the same shape. */
    struct TransformComponent
    {
        osg::Vec3 position;
        osg::Vec3 scale;
        osg::Quat rotation;
        TransformComponent() : scale(1.0f, 1.0f, 1.0f) {}
        TransformComponent(const osg::Vec3& p) : position(p), scale(1.0f, 1.0f, 1.0f) {}

        osg::Matrix matrix() const
        {
            return osg::Matrix::scale(scale) * osg::Matrix::rotate(rotation)
                 * osg::Matrix::translate(position);
        }
    };

    /** osg::ref_ptr keeps OSG nodes alive when an entity is destroyed. Never use
        a raw osg::Node* here: EnTT moves components when its pools are compacted. */
    struct SceneNodeComponent
    {
        osg::ref_ptr<osg::Node> node;
        SceneNodeComponent() {}
        SceneNodeComponent(osg::Node* n) : node(n) {}
    };

    struct NameComponent
    {
        std::string name;
        NameComponent() {}
        NameComponent(const std::string& n) : name(n) {}
    };

    /** Thin C++ bridge between EnTT and osgVerse. The registry stays an EnTT
        registry (no hiding), so games can use views/groups/dispatcher directly;
        this class only adds the OSG node lifecycle and a few naming helpers. */
    class EnttWorld : public osg::Referenced
    {
    public:
        typedef entt::entity Entity;

        EnttWorld();

        Entity create(const std::string& name = "");
        void destroy(Entity e);
        bool valid(Entity e) const;
        Entity find(const std::string& name) const;
        const std::string& name(Entity e) const;

        template<typename T, typename... Args>
        T& add(Entity e, Args&&... args)
        {
            T& c = _registry.emplace<T>(e, std::forward<Args>(args)...);
            return c;
        }
        template<typename T> T* get(Entity e) { return _registry.try_get<T>(e); }
        template<typename T> const T* get(Entity e) const { return _registry.try_get<T>(e); }
        template<typename T> bool has(Entity e) const { return _registry.all_of<T>(e); }
        template<typename T> void remove(Entity e) { _registry.remove<T>(e); }
        template<typename... Ts> auto view() { return _registry.view<Ts...>(); }
        template<typename... Ts> auto view() const { return _registry.view<Ts...>(); }

        entt::registry& registry() { return _registry; }
        const entt::registry& registry() const { return _registry; }
        entt::dispatcher& dispatcher() { return _dispatcher; }

        /** Create an entity that owns an OSG node and an identity transform */
        Entity addSceneNode(osg::Node* node, const std::string& name = "");

        /** Push TransformComponent values into osg::MatrixTransform nodes and
            attach orphan nodes to the group set by setRoot(). Call once per frame. */
        void syncSceneNodes();

        void setRoot(osg::Group* root) { _root = root; }
        osg::Group* root() const { return _root.get(); }

    protected:
        entt::registry _registry;
        entt::dispatcher _dispatcher;
        osg::observer_ptr<osg::Group> _root;
        std::map<std::string, Entity> _nameMap;
    };

    /** ScriptBase adapter: lets JSON/Python scripts create and query entities
        without exposing EnTT templates. Game-specific commands can be added by
        overriding create/get in the game's own subclass. */
    class EnttScript : public ScriptBase
    {
    public:
        explicit EnttScript(EnttWorld* world = NULL);

        using ScriptBase::create;
        virtual Result create(const std::string& compName, const PropertyMap& properties);
        virtual Result remove(const std::string& nodePath);
        virtual Result get(const std::string& nodePath, const std::string& key);

        void setWorld(EnttWorld* w) { _world = w; }
        EnttWorld* getWorld() { return _world.get(); }

    protected:
        osg::ref_ptr<EnttWorld> _world;
    };
}

#endif
