#include "EnttBridge.h"
#include <osgDB/ReadFile>
#include <cstdio>

namespace osgVerse
{
    EnttWorld::EnttWorld() {}

    EnttWorld::Entity EnttWorld::create(const std::string& name)
    {
        Entity e = _registry.create();
        add<NameComponent>(e, name);
        if (!name.empty()) _nameMap[name] = e;
        return e;
    }

    void EnttWorld::destroy(Entity e)
    {
        if (!valid(e)) return;
        const NameComponent* nc = get<NameComponent>(e);
        if (nc && !nc->name.empty())
        {
            std::map<std::string, Entity>::iterator itr = _nameMap.find(nc->name);
            if (itr != _nameMap.end() && itr->second == e) _nameMap.erase(itr);
        }
        _registry.destroy(e);
    }

    bool EnttWorld::valid(Entity e) const { return _registry.valid(e); }

    EnttWorld::Entity EnttWorld::find(const std::string& name) const
    {
        std::map<std::string, Entity>::const_iterator itr = _nameMap.find(name);
        return (itr == _nameMap.end()) ? entt::null : itr->second;
    }

    const std::string& EnttWorld::name(Entity e) const
    {
        static const std::string s_empty;
        const NameComponent* nc = get<NameComponent>(e);
        return nc ? nc->name : s_empty;
    }

    EnttWorld::Entity EnttWorld::addSceneNode(osg::Node* node, const std::string& name)
    {
        Entity e = create(name);
        add<SceneNodeComponent>(e, node);
        add<TransformComponent>(e);
        if (node && !node->getNumParents() && _root.valid()) _root->addChild(node);
        return e;
    }

    void EnttWorld::syncSceneNodes()
    {
        auto view = _registry.view<TransformComponent, SceneNodeComponent>();
        for (auto e : view)
        {
            const TransformComponent& t = view.get<TransformComponent>(e);
            osg::Node* node = view.get<SceneNodeComponent>(e).node.get();
            osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(node);
            if (mt) mt->setMatrix(t.matrix());
            if (node && !node->getNumParents() && _root.valid()) _root->addChild(node);
        }
    }

    EnttScript::EnttScript(EnttWorld* world) : _world(world) {}

    ScriptBase::Result EnttScript::create(const std::string& compName, const PropertyMap& properties)
    {
        if (!_world.valid())
            return Result(-1, "EnttScript requires an EnttWorld");

        if (compName == "entity" || compName == "scene_node")
        {
            std::string name = "entity";
            PropertyMap::const_iterator itr = properties.find("name");
            if (itr != properties.end()) name = itr->second;

            osg::Node* node = NULL;
            if (compName == "scene_node") node = new osg::MatrixTransform;
            EnttWorld::Entity e = node ? _world->addSceneNode(node, name) : _world->create(name);

            if (node)
            {
                itr = properties.find("position");
                if (itr != properties.end())
                {
                    osg::Vec3 p(0.0f, 0.0f, 0.0f);
                    if (sscanf(itr->second.c_str(), "%f,%f,%f", &p.x(), &p.y(), &p.z()) == 3)
                    {
                        TransformComponent* t = _world->get<TransformComponent>(e);
                        if (t) t->position = p;
                    }
                }
                return Result(std::to_string(static_cast<int>(e)), node);
            }
            return Result(std::to_string(static_cast<int>(e)), NULL);
        }
        return ScriptBase::create(compName, properties);
    }

    ScriptBase::Result EnttScript::remove(const std::string& nodePath)
    {
        if (!_world.valid()) return Result(-1, "EnttScript requires an EnttWorld");
        EnttWorld::Entity e = _world->find(nodePath);
        if (e == entt::null) return ScriptBase::remove(nodePath);
        _world->destroy(e);
        return Result(0);
    }

    ScriptBase::Result EnttScript::get(const std::string& nodePath, const std::string& key)
    {
        if (_world.valid())
        {
            EnttWorld::Entity e = _world->find(nodePath);
            if (e != entt::null && key == "name")
                return Result(_world->name(e), NULL);
        }
        return ScriptBase::get(nodePath, key);
    }
}
