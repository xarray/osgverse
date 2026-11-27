#ifndef OSGVERSE_VIEWER_INSPECTOR_H
#define OSGVERSE_VIEWER_INSPECTOR_H

#include <osg/Group>
#include <osg/Node>
#include <osg/Drawable>
#include <osg/ref_ptr>
#include <osgGA/GUIEventHandler>
#include <osgViewer/View>
#include <string>
#include <vector>

namespace osgVerse
{
    class Pipeline;
    class NodeSelector;
    class TweenAnimation;
    class PlayerAnimation;
    class ImGuiManager;
    struct IntersectionResult;
    struct InspectorPanel;

    /** Object inspector for the standard-pipeline viewer:
        - Ctrl + left click picks the drawable under the cursor (or its Geode when the drawable
          is not a node) and shows it with a NodeSelector bound box;
        - a right-side ImGui panel (hidden while nothing is selected) shows the object type
          with arrows to walk to a coarser/finer level, its name, descriptions and the
          user-data objects (BIM ElementInfoObject / PropertySetObject included);
        - when the selection owns a TweenAnimation or a PlayerAnimation the panel also shows
          a clip selector, play/stop buttons and a progress bar. */
    class ViewerInspector : public osgGA::GUIEventHandler
    {
    public:
        ViewerInspector(osgViewer::View* view, Pipeline* pipeline,
                        osg::Group* hostRoot, osg::Node* sceneRoot);

        /** Create the POST_RENDER camera, the NodeSelector and the ImGui panel. Call it once,
            after setupStandardPipeline() so that the pipeline forward camera already exists. */
        void apply();

        /** Select an object directly (NULL clears the selection); the panel follows it */
        void selectNode(osg::Node* node);

        osg::Node* getSelectedNode() const;
        osg::Drawable* getSelectedDrawable() const { return _selectedDrawable.get(); }
        bool hasSelection() const { return getSelectedNode() != NULL; }

        const std::vector<osg::ref_ptr<osg::Node>>& getSelectionLevels() const { return _levels; }
        int getSelectionLevel() const { return _level; }
        void setSelectionLevel(int level);

        TweenAnimation* getTweenAnimation() const { return _tween.get(); }
        PlayerAnimation* getPlayerAnimation() const { return _player.get(); }
        const std::string& getPlayerAnimationKey() const { return _playerKey; }
        void setPlayerAnimationKey(const std::string& key) { _playerKey = key; }

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa);

    protected:
        virtual ~ViewerInspector();

        void selectFromIntersection(const IntersectionResult& result);
        void clearSelection();
        void updateSelection();
        void updateAnimations();

        osg::observer_ptr<osgViewer::View> _view;
        osg::observer_ptr<Pipeline> _pipeline;
        osg::observer_ptr<osg::Group> _hostRoot;
        osg::observer_ptr<osg::Node> _sceneRoot;

        osg::ref_ptr<osg::Group> _auxRoot;
        osg::ref_ptr<osg::Camera> _camera;
        osg::ref_ptr<NodeSelector> _selector;
        osg::ref_ptr<ImGuiManager> _imgui;
        osg::ref_ptr<InspectorPanel> _panel;

        std::vector<osg::ref_ptr<osg::Node>> _levels;  // scene root -> selected level
        int _level;
        osg::observer_ptr<osg::Drawable> _selectedDrawable;  // geometry under the cursor
        osg::ref_ptr<TweenAnimation> _tween;
        osg::ref_ptr<PlayerAnimation> _player;
        std::string _playerKey;
        bool _applied;

        // Ctrl + left click detection: the press position tells a click from a camera drag
        float _pushX, _pushY;
        bool _pushed;
    };
}

#endif
