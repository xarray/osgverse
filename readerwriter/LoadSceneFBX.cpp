#include <osg/io_utils>
#include <osg/Version>
#include <osg/ValueObject>
#include <osg/AnimationPath>
#include <osg/Texture2D>
#include <osg/Material>
#include <osg/Geometry>
#include <osgDB/ConvertUTF>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgUtil/SmoothingVisitor>
#include <osg/Quat>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>
#include <set>

#include "pipeline/Utilities.h"
#include "readerwriter/Utilities.h"
#include "animation/TweenAnimation.h"
#include "animation/BlendShapeAnimation.h"
#include "LoadSceneFBX.h"

#define DISABLE_SKINNING_DATA 0

static osg::Image* createDefaultImageForColor(const osg::Vec4& color)
{
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE);
    image->setInternalTextureFormat(GL_RGBA8);

    osg::Vec4ub* ptr = (osg::Vec4ub*)image->data();
    *ptr = osg::Vec4ub(color[0] * 255, color[1] * 255, color[2] * 255, color[3] * 255);
    return image.release();
}

namespace osgVerse
{
    namespace
    {
        ufbx_load_opts createFbxLoadOptions()
        {
            ufbx_load_opts opts = {};
            opts.load_external_files = true;
            opts.ignore_missing_external_files = true;
            opts.generate_missing_normals = true;
            opts.pivot_handling = UFBX_PIVOT_HANDLING_RETAIN;
            opts.target_axes.right = UFBX_COORDINATE_AXIS_POSITIVE_X;
            opts.target_axes.up = UFBX_COORDINATE_AXIS_POSITIVE_Z;
            opts.target_axes.front = UFBX_COORDINATE_AXIS_NEGATIVE_Y;
            //opts.space_conversion = UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS;
            opts.target_unit_meters = 1.0f;
            return opts;
        }

        inline osg::Vec3 fbxToVec3(const ufbx_vec3& v) { return osg::Vec3(v.x, v.y, v.z); }
        inline osg::Quat fbxToQuat(const ufbx_quat& v) { return osg::Quat(v.x, v.y, v.z, v.w); }

        bool nodeHasBoneDescendant(const ufbx_node* node)
        {
            if (!node) return false;
            if (node->bone) return true;
            for (size_t i = 0; i < node->children.count; ++i)
            {
                if (nodeHasBoneDescendant(node->children.data[i])) return true;
            }
            return false;
        }

        void convertFbxAnimationProp(PlayerAnimation::AnimationData& anim,
                                     const ufbx_anim_prop& prop, int order)
        {
            ufbx_anim_value* animValues = prop.anim_value;
            if (!animValues) return;
            std::map<double, osg::Vec3> kfMap;
            std::string propName(prop.prop_name.data, prop.prop_name.length);
            osg::Vec3 def = fbxToVec3(animValues->default_value);
            for (int i = 0; i < 3; ++i)
            {
                ufbx_anim_curve* animCurve = animValues->curves[i]; if (!animCurve) continue;
                for (size_t k = 0; k < animCurve->keyframes.count; ++k)
                {
                    double t = animCurve->keyframes[k].time;
                    if (kfMap.find(t) == kfMap.end()) kfMap[t] = def;
                    kfMap[t][i] = animCurve->keyframes[k].value;
                }
            }

            std::vector<std::pair<float, osg::Vec3>> keyframes; if (kfMap.empty()) return;
            for (std::map<double, osg::Vec3>::iterator it = kfMap.begin(); it != kfMap.end(); ++it)
                keyframes.push_back(std::pair<float, osg::Vec3>((float)it->first, it->second));

            ufbx_rotation_order rotOrder = (ufbx_rotation_order)order;
            if (propName.find(UFBX_Lcl_Translation) != std::string::npos)
                anim._positionFrames.swap(keyframes);
            else if (propName.find(UFBX_Lcl_Scaling) != std::string::npos)
                anim._scaleFrames.swap(keyframes);
            else if (propName.find(UFBX_Lcl_Rotation) != std::string::npos)
            {
                anim._rotationFrames.resize(keyframes.size());
                for (size_t i = 0; i < keyframes.size(); ++i)
                {
                    std::pair<float, osg::Vec3>& kf = keyframes[i]; osg::Vec3& v = kf.second;
                    ufbx_quat q = ufbx_euler_to_quat({v[0], v[1], v[2]}, rotOrder);
                    anim._rotationFrames[i] = std::pair<float, osg::Vec4>(kf.first, fbxToQuat(q).asVec4());
                }
            }
            else if (propName == "lockInfluenceWeights") { /* skinning flag, not a transform */ }
            else OSG_NOTICE << "[LoaderFBX] Unknown animation prop-name: " << propName << "\n";
        }

        osg::Matrix fbxMatrixToOsg(const ufbx_matrix& m)
        {
            return osg::Matrix(m.m00, m.m10, m.m20, 0.0,
                               m.m01, m.m11, m.m21, 0.0,
                               m.m02, m.m12, m.m22, 0.0,
                               m.m03, m.m13, m.m23, 1.0);
        }

        osg::Matrix fbxTransformToOsg(const ufbx_transform& transform)
        {
            ufbx_matrix m = ufbx_transform_to_matrix(&transform);
            return fbxMatrixToOsg(m);
        }

        osg::Matrix extractRotationMatrix(const osg::Matrix& m)
        {
            osg::Vec3 rows[3];
            for (int i = 0; i < 3; ++i)
            {
                rows[i] = osg::Vec3(m(i, 0), m(i, 1), m(i, 2));
                if (!rows[i].normalize()) rows[i] = (i == 0 ? osg::X_AXIS :
                                                     (i == 1 ? osg::Y_AXIS : osg::Z_AXIS));
            }
            rows[2] = rows[0] ^ rows[1];
            if (rows[2].normalize()) rows[1] = rows[2] ^ rows[0];
            osg::Matrix r;
            for (int i = 0; i < 3; ++i)
            {
                r(i, 0) = rows[i].x(); r(i, 1) = rows[i].y();
                r(i, 2) = rows[i].z(); r(i, 3) = 0.0;
            }
            r(3, 0) = r(3, 1) = r(3, 2) = 0.0; r(3, 3) = 1.0;
            return r;
        }

        osg::Quat rotationMatrixToQuat(const osg::Matrix& m)
        {
            osg::Vec3 t, s; osg::Quat q, so;
            m.decompose(t, q, s, so);
            float len = q.length();
            if (len > 1e-8f) q = osg::Quat(q.x() / len, q.y() / len, q.z() / len, q.w() / len);
            return q;
        }
    }

    LoaderFBX::LoaderFBX(std::istream& in, const std::string& d, int pbr, bool skinning)
        : _scene(NULL), _workingDir(d + "/"), _usingMaterialPBR(pbr), _enableSkinning(skinning)
    {
        std::istreambuf_iterator<char> eos;
        std::vector<char> data(std::istreambuf_iterator<char>(in), eos);
        if (data.empty()) { OSG_WARN << "[LoaderFBX] Unable to read from stream\n"; return; }

        ufbx_error error; ufbx_load_opts opts = createFbxLoadOptions();
        _scene = ufbx_load_memory((void*)&data[0], data.size(), &opts, &error);
        if (error.type != UFBX_ERROR_NONE)
        {
            std::string desc(error.description.data, error.description.length);
            OSG_NOTICE << "[LoaderFBX] Error " << error.type << ": " << desc << "\n";
        }
        if (!_scene)
            { OSG_WARN << "[LoaderFBX] Unable to parse FBX scene\n"; return; }
#if false
        OSG_NOTICE << "\n============ AnimLayers:  " << _scene->anim_layers.count << "\n";
        OSG_NOTICE << "============ Characters:  " << _scene->characters.count << "\n";
        OSG_NOTICE << "============ Bones:       " << _scene->bones.count << "\n";
        OSG_NOTICE << "============ BlendShapes: " << _scene->blend_shapes.count << "\n";
        OSG_NOTICE << "============ TexFiles:    " << _scene->texture_files.count << "\n";
        OSG_NOTICE << "============ Cameras:     " << _scene->cameras.count << "\n";
        OSG_NOTICE << "============ Lights:      " << _scene->lights.count << "\n";
#endif

        _root = new osg::MatrixTransform; _root->setName("FbxRoot");
        createNode(NULL, _root.get(), _scene->root_node);
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
        _root->getOrCreateStateSet()->setMode(GL_NORMALIZE, osg::StateAttribute::ON);
#endif

        // Handle character skeletons: one PlayerAnimation per FBX, combining all skinned
        // geodes/meshes. Previously one player was created per geode, which meant only one
        // of a multi-mesh character's meshes got the loaded animation tracks.
        osg::Matrix invRootMatrix = osg::Matrix::inverse(_root->getMatrix());
        std::map<osg::Transform*, osg::observer_ptr<PlayerAnimation>> boneToAnimationMap;
        std::map<PlayerAnimation*, std::vector<osg::Transform*>> animatorBoneListMap;
        if (!_skinningDataMap.empty())
        {
            std::vector<osg::Transform*> nodeList;
            for (size_t k = 0; k < _scene->nodes.count; ++k)
            {
                unsigned int nodeId = _scene->nodes[k]->typed_id;
                if (_boneToNodeMap.find(nodeId) == _boneToNodeMap.end()) continue;

                osg::Transform* t = _boneToNodeMap[nodeId].get();
                nodeList.push_back(t);
            }

            osg::Transform* rootBone = NULL;
            for (size_t b = 0; b < nodeList.size(); ++b)
            {
                osg::Node* parent = nodeList[b]->getNumParents() > 0 ? nodeList[b]->getParent(0) : NULL;
                bool parentIsBone = false;
                for (size_t k = 0; k < nodeList.size(); ++k)
                { if (nodeList[k] == parent) { parentIsBone = true; break; } }
                if (!parentIsBone) { rootBone = nodeList[b]; break; }
            }
            if (!rootBone && !nodeList.empty()) rootBone = nodeList[0];

            osg::Matrix characterWorld;
            if (rootBone && rootBone->getNumParents() > 0)
            {
                osg::MatrixList matrices = rootBone->getParent(0)->getWorldMatrices();
                if (!matrices.empty()) characterWorld = matrices.front();
            }
            osg::Matrix toCharacter = osg::Matrix::inverse(characterWorld);

            std::map<osg::Geometry*, PlayerAnimation::GeometryJointData> jointDataMap;
            std::vector<osg::Geometry*> meshList;
            std::vector<osg::Geode*> originalMeshes;
            for (std::map<osg::Geode*, SkinningData>::iterator it = _skinningDataMap.begin();
                 it != _skinningDataMap.end(); ++it)
            {
                SkinningData& sd = it->second; ufbx_skin_deformer* skin = sd.deformer;
                for (std::map<osg::Geometry*, std::vector<SkinningData::JointWeights>>::iterator
                     it2 = sd.skinningDataList.begin(); it2 != sd.skinningDataList.end(); ++it2)
                {
                    PlayerAnimation::GeometryJointData& jointData = jointDataMap[it2->first];
                    std::map<osg::Transform*, osg::Matrixf>& invPoses = jointData._invBindPoseMap;
                    std::map<osg::Transform*, osg::Matrixf>& bindToRest = jointData._bindToRestMap;
                    jointData._stateset = it2->first->getStateSet(); meshList.push_back(it2->first);
                    jointData._toCharacter = toCharacter;

                    // Compute skinning weights
                    std::vector<SkinningData::JointWeights>& jWeights = it2->second;
                    jointData._weightList.resize(jWeights.size());
                    for (size_t i = 0; i < jWeights.size(); ++i)
                    {
                        SkinningData::JointWeights& jw0 = jWeights[i];
                        PlayerAnimation::GeometryJointData::JointWeights& jw1 = jointData._weightList[i];
                        for (size_t j = 0; j < jw0.size(); ++j)
                        {
                            unsigned int clusterId = jw0[j].first; float w = jw0[j].second;
                            ufbx_skin_cluster* cluster = skin->clusters.data[clusterId];
                            ufbx_node* boneNode = cluster ? cluster->bone_node : NULL;
                            if (!boneNode)
                            {
                                OSG_NOTICE << "[LoaderFBX] Failed to get bone from cluster ID " << clusterId << " of "
                                           << "skeletal character " << it->first->getName() << "\n"; continue;
                            }

                            unsigned int boneId = boneNode->typed_id;
                            if (_boneToNodeMap.find(boneId) == _boneToNodeMap.end())
                            {
                                ufbx_bone* bone = _scene->bones[boneId]; std::string bName(bone->name.data, bone->name.length);
                                OSG_NOTICE << "[LoaderFBX] Failed to match bone " << bName << " (ID " << boneId << ") to any node\n";
                            }
                            else
                            {
                                osg::Transform* t = _boneToNodeMap[boneId].get();
                                jw1.push_back(std::pair<osg::Transform*, float>(t, w));

                                // The mesh is skinned in the cluster bind pose, which may differ from
                                // the bone node rest pose used by the OZZ skeleton (e.g. a rig whose
                                // bind pose is an A-pose while the nodes rest in a relaxed pose). The
                                // inverse bind pose therefore comes from the node rest, and the
                                // bind->rest delta retargets the vertices into the rest pose.
                                osg::MatrixList worldMatrices = t->getWorldMatrices();
                                if (!worldMatrices.empty())
                                {
                                    osg::Matrix restChar = worldMatrices.front() * toCharacter;
                                    osg::Matrix bindChar = toMatrix(cluster->bind_to_world) * toCharacter;
                                    invPoses[t] = osg::Matrixf(osg::Matrix::inverse(restChar));
                                    bindToRest[t] = osg::Matrixf(
                                        osg::Matrix::inverse(bindChar) * restChar);
                                }
                            }
                        }
                    }  // for (size_t i = 0; i < jWeights.size(); ++i)
                }
                originalMeshes.push_back(it->first);
            }

            // Create one animation callback for all meshes of this FBX
            if (!nodeList.empty() && !meshList.empty())
            {
#if !DISABLE_SKINNING_DATA
                osg::ref_ptr<PlayerAnimation> player = new PlayerAnimation;
                player->setName("FbxPlayer"); player->setModelRoot(_root.get());
                if (player->initialize(nodeList, meshList, jointDataMap))
                {
                    for (size_t k = 0; k < nodeList.size(); ++k) boneToAnimationMap[nodeList[k]] = player.get();
                    animatorBoneListMap[player.get()] = nodeList;

                    osg::ref_ptr<osg::Geode> meshRoot = new osg::Geode;
                    meshRoot->setName("CharacterGeode");
                    meshRoot->addUpdateCallback(player.get());

                    osg::ref_ptr<osg::MatrixTransform> meshRootMT = new osg::MatrixTransform;
                    // Vertices are baked into the character space, so place the mesh node with
                    // characterWorld (relative to the FBX root) instead of the root itself
                    meshRootMT->setMatrix(characterWorld * invRootMatrix);
                    meshRootMT->addChild(meshRoot.get()); _root->addChild(meshRootMT.get());
                    for (size_t k = 0; k < originalMeshes.size(); ++k)
                    {
                        originalMeshes[k]->setNodeMask(0);  // FIXME: ugly to hide original meshes
                        originalMeshes[k]->setUserValue("OriginalPlayerMesh", true);
                    }
                }
#endif
            }
        }

        // Handle animations
        for (size_t i = 0; i < _scene->anim_stacks.count; ++i)
        {
            ufbx_anim_stack* st = _scene->anim_stacks[i]; std::string name(st->name.data, st->name.length);
            std::map<osg::Transform*, PlayerAnimation::AnimationData> boneAnimMap;
            for (size_t j = 0; j < st->layers.count; ++j)
            {
                if (j > 0) { OSG_NOTICE << "[LoaderFBX] Unsupported animation layer "<< j << " of " << name << "\n"; }  // TODO
                else createAnimation(st->layers[j], name, st->time_begin, st->time_end, boneAnimMap);
            }

            if (!boneToAnimationMap.empty())
            {
                osg::observer_ptr<PlayerAnimation> player;
                for (std::map<osg::Transform*, PlayerAnimation::AnimationData>::iterator
                     it = boneAnimMap.begin(); it != boneAnimMap.end(); ++it)
                {
                    std::map<osg::Transform*, osg::observer_ptr<PlayerAnimation>>::iterator pit =
                        boneToAnimationMap.find(it->first);
                    if (pit != boneToAnimationMap.end() && pit->second.valid())
                    { player = pit->second; break; }
                }
                if (!player.valid() && !animatorBoneListMap.empty())
                    player = animatorBoneListMap.begin()->first;

                if (player.valid() && animatorBoneListMap.find(player.get()) != animatorBoneListMap.end())
                {
                    if (!boneAnimMap.empty())
                        player->loadAnimation(name, animatorBoneListMap[player.get()], boneAnimMap);
                    std::vector<PlayerAnimation::BlendShapeAnimationTrack> bsTracks;
                    if (st->layers.count > 0)
                        collectBlendShapeAnimation(st->layers[0], st->time_begin, st->time_end, bsTracks);
                    if (!bsTracks.empty() && !boneAnimMap.empty())
                        player->loadBlendShapeAnimation(name, bsTracks);
                }
            }
        }
    }

    LoaderFBX::~LoaderFBX()
    {
        if (_scene != NULL) ufbx_free_scene(_scene);
    }

    void LoaderFBX::createNode(osg::Group* parent, osg::MatrixTransform* node, ufbx_node* srcNode)
    {
        if (_nodes.find(srcNode->typed_id) == _nodes.end())
        {
            if (srcNode->mesh)
                node->addChild(createMesh(toMatrix(srcNode->geometry_to_node), srcNode->mesh));
            node->setMatrix(toMatrix(srcNode->node_to_parent));
            node->setName(std::string(srcNode->name.data, srcNode->name.length));
            _boneToNodeMap[srcNode->typed_id] = node;
            _nodes[srcNode->typed_id] = node;
            
            for (size_t i = 0; i < srcNode->children.count; ++i)
            {
                osg::ref_ptr<osg::MatrixTransform> child = new osg::MatrixTransform;
                createNode(node, child.get(), srcNode->children[i]);
            }
        }
        else
            node = _nodes[srcNode->typed_id].get();
        if (parent) parent->addChild(node);
    }

    void LoaderFBX::createAnimation(ufbx_anim_layer* layer, const std::string& group, double t0, double t1,
                                    std::map<osg::Transform*, PlayerAnimation::AnimationData>& boneAnimMap)
    {
        typedef std::pair<std::vector<ufbx_anim_prop>, std::pair<int, bool>> AnimationChannel;
        std::map<osg::MatrixTransform*, AnimationChannel> nodeAnimChannels;
        std::map<osg::MatrixTransform*, osg::Vec3> nodePivots;
        for (size_t i = 0; i < layer->anim_props.count; ++i)
        {
            const ufbx_anim_prop& prop = layer->anim_props[i];
            switch (prop.element->type)
            {
            case UFBX_ELEMENT_NODE:
                if (_nodes.find(prop.element->typed_id) != _nodes.end())
                {
                    ufbx_node* srcNode = _scene->nodes[prop.element->typed_id]; osg::Vec3 pivot;
                    for (size_t p = 0; p < srcNode->props.props.count; ++p)
                    {
                        ufbx_prop& prop = srcNode->props.props[p];
                        std::string pName(prop.name.data, prop.name.length);
                        if (pName == UFBX_RotationPivot) pivot = toVec3(prop.value_vec3);
                    }

                    osg::MatrixTransform* mt = _nodes[prop.element->typed_id].get(); nodePivots[mt] = pivot;
                    AnimationChannel& ch = nodeAnimChannels[mt]; int order = (int)srcNode->rotation_order;
                    bool isSkeleton = (srcNode->bone != NULL) ||
                        (!_skinningDataMap.empty() && nodeHasBoneDescendant(srcNode));
                    ch.first.push_back(prop); ch.second = std::pair<int, bool>(order, isSkeleton);
                }
                break;
            case UFBX_ELEMENT_MESH:
                {   // Some exporters duplicate blend-shape weights as animated mesh custom properties
                    std::string pName(prop.prop_name.data ? prop.prop_name.data : "", prop.prop_name.length);
                    if (_blendShapeNames.find(pName) == _blendShapeNames.end())
                        OSG_NOTICE << "[LoaderFBX] Animation on 'mesh' not implemented: " << pName << "\n";
                }
                break;
            case UFBX_ELEMENT_CAMERA:
                OSG_NOTICE << "[LoaderFBX] Animation on 'camera' not implemented: " << prop.prop_name.data << "\n"; break;  // TODO
            case UFBX_ELEMENT_BLEND_CHANNEL:
                // Collected as weighted blend-shape tracks by collectBlendShapeAnimation()
                break;
            default:
                OSG_NOTICE << "[LoaderFBX] Animation on " << prop.element->type << " not implemented: " << prop.prop_name.data << "\n"; break;
            }
        }

        // Handle per-node animation data
        std::string layerName(layer->name.data, layer->name.length);
        for (std::map<osg::MatrixTransform*, AnimationChannel>::iterator it = nodeAnimChannels.begin();
             it != nodeAnimChannels.end(); ++it)
        {
            PlayerAnimation::AnimationData animData; std::vector<ufbx_anim_prop>& props = it->second.first;
            osg::MatrixTransform* mt = it->first; std::pair<int, bool>& orderAndBone = it->second.second;
            for (size_t i = 0; i < props.size(); ++i) createAnimation(animData, layer, props[i], orderAndBone.first);

            osg::Vec3 pivot = nodePivots[mt];
            if (!orderAndBone.second)
            {   // non-skeleton animations
                TweenAnimation* tween = dynamic_cast<TweenAnimation*>(mt->getUpdateCallback());
                if (!tween) { tween = new TweenAnimation; mt->addUpdateCallback(tween); }
                tween->setPivotPoint(pivot); tween->addAnimation(layerName, animData.toAnimationPath());
            }
            else
                boneAnimMap[mt] = animData;
        }
    }

    void LoaderFBX::createAnimation(PlayerAnimation::AnimationData& anim,
                                    ufbx_anim_layer* layer, const ufbx_anim_prop& prop, int order)
    {
        convertFbxAnimationProp(anim, prop, order);
    }

    void LoaderFBX::collectBlendShapeAnimation(
        ufbx_anim_layer* layer, double t0, double t1,
        std::vector<PlayerAnimation::BlendShapeAnimationTrack>& tracks)
    {
        if (!layer) return;
        double duration = t1 - t0; if (duration <= 1e-6) duration = 1.0;
        for (size_t i = 0; i < layer->anim_props.count; ++i)
        {
            const ufbx_anim_prop& prop = layer->anim_props[i];
            if (!prop.element || prop.element->type != UFBX_ELEMENT_BLEND_CHANNEL) continue;
            ufbx_blend_channel* chan = (ufbx_blend_channel*)prop.element;
            std::map<ufbx_blend_channel*, std::vector<BlendShapeTarget>>::iterator tit =
                _blendShapeTargets.find(chan);
            if (tit == _blendShapeTargets.end()) continue;
            ufbx_anim_value* animValue = prop.anim_value; if (!animValue) continue;

            std::map<double, float> kfMap;
            for (int c = 0; c < 3; ++c)
            {
                ufbx_anim_curve* curve = animValue->curves[c]; if (!curve) continue;
                for (size_t k = 0; k < curve->keyframes.count; ++k)
                    kfMap[curve->keyframes[k].time] = (float)curve->keyframes[k].value;
            }
            if (kfMap.empty())
            {   // Constant weight (no animated curve); keep it only if non-zero
                float def = (float)animValue->default_value.x;
                if (std::fabs(def) < 1e-4f) continue;
                kfMap[t0] = def;
            }
            bool anyNonZero = false;
            for (std::map<double, float>::iterator it = kfMap.begin(); it != kfMap.end(); ++it)
                if (std::fabs(it->second) > 1e-4f) { anyNonZero = true; break; }
            if (!anyNonZero) continue;  // skip all-zero tracks to keep manual blendshape sliders usable

            std::vector<std::pair<float, float>> frames; frames.reserve(kfMap.size());
            for (std::map<double, float>::iterator it = kfMap.begin(); it != kfMap.end(); ++it)
            {
                float ratio = (float)((it->first - t0) / duration);
                ratio = osg::clampBetween(ratio, 0.0f, 1.0f);
                frames.push_back(std::pair<float, float>(ratio, it->second * 0.01f));
            }
            const std::vector<BlendShapeTarget>& targets = tit->second;
            for (size_t t = 0; t < targets.size(); ++t)
            {
                PlayerAnimation::BlendShapeAnimationTrack track;
                track.callback = targets[t].callback; track.shapeIndex = targets[t].shapeIndex;
                track.frames = frames; tracks.push_back(track);
            }
        }
    }

    osg::Node* LoaderFBX::createMesh(const osg::Matrix& matrix, ufbx_mesh* srcMesh)
    {
        size_t max_parts = 0, max_triangles = 0, num_blend_shapes = 0, num_bones = 0;
        for (size_t pi = 0; pi < srcMesh->material_parts.count; pi++)
        {
            ufbx_mesh_part *part = &(srcMesh->material_parts.data[pi]);
            if (part->num_triangles == 0) continue;
            max_parts += 1; max_triangles = osg::maximum(max_triangles, part->num_triangles);
        }

        struct MeshVertex
        {
            osg::Vec3 position, normal, tangent;
            osg::Vec2 uv; osg::Vec4 color; unsigned int index;
        };
        struct SkinVertex { uint32_t bone_index[4]; float bone_weight[4]; };

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName(std::string(srcMesh->name.data, srcMesh->name.length));
        bool withColors = srcMesh->vertex_color.exists;
        bool withNormals = srcMesh->vertex_normal.exists;
        bool withTangents = srcMesh->vertex_tangent.exists;
        bool withUVs = srcMesh->vertex_uv.exists;
        
        // Temporary buffers
        size_t num_tri_indices = srcMesh->max_face_triangles * 3;
        std::vector<uint32_t> tri_indices(num_tri_indices);
        std::vector<uint32_t> indices(max_triangles * 3);
        std::vector<MeshVertex> vertices(max_triangles * 3);
        std::vector<SkinVertex> skin_vertices(max_triangles * 3);
        std::vector<SkinVertex> mesh_skin_vertices(srcMesh->num_vertices);

        // Instance handling
        if (srcMesh->instances.count > 1) {}  // TODO

        // Pre-calculate skinned vertex data
        ufbx_skin_deformer* skin = NULL;
        if (_enableSkinning && srcMesh->skin_deformers.count > 0)
        {
            SkinningData& sd = _skinningDataMap[geode.get()];
            skin = srcMesh->skin_deformers.data[0]; sd.deformer = skin;
            for (size_t ci = 0; ci < skin->clusters.count; ci++)
            {
                ufbx_skin_cluster* cluster = skin->clusters.data[ci];
                sd.boneIndexAndMatrices.push_back(
                    std::pair<int, osg::Matrix>(cluster->bone_node->typed_id, toMatrix(cluster->geometry_to_bone)));
                num_bones++;
            }

            // Pre-calculate the skinned vertex bones/weights for each vertex
            for (size_t vi = 0; vi < srcMesh->num_vertices; vi++)
            {
                size_t num_weights = 0; uint32_t clusters[4] = { 0 };
                float total_weight = 0.0f, weights[4] = { 0.0f };

                // Pick the first N weights to use and get a reasonable approximation of the skinning
                ufbx_skin_vertex vertex_weights = skin->vertices.data[vi];
                for (size_t wi = 0; wi < vertex_weights.num_weights; wi++)
                {
                    if (num_weights >= 4) break;
                    ufbx_skin_weight weight = skin->weights.data[vertex_weights.weight_begin + wi];
                    //if (weight.cluster_index >= MAX_BONES) continue;

                    ufbx_skin_cluster* cluster = skin->clusters.data[weight.cluster_index];
                    total_weight += (float)weight.weight;
                    clusters[num_weights] = (uint32_t)weight.cluster_index;
                    weights[num_weights] = (float)weight.weight; num_weights++;
                }

                // Normalize and quantize the weights to 8 bits
                if (total_weight > 0.0f)
                {
                    SkinVertex& skin_vert = mesh_skin_vertices[vi]; float sum = 0.0f;
                    for (size_t i = 0; i < 4; i++)
                    {
                        float weight = (float)weights[i] / total_weight; sum += weight;
                        skin_vert.bone_weight[i] = weight;
                        skin_vert.bone_index[i] = clusters[i];
                    }
                    skin_vert.bone_weight[0] += 1.0 - sum;
                }
            }
        }

        // Split the mesh into parts by material
        ufbx_vec4 default_v4 = {0}; ufbx_vec3 default_v3 = {0}; ufbx_vec2 default_v2 = {0};
        std::map<osg::Geometry*, std::vector<unsigned int>> srcMeshIndexMap;
        for (size_t pi = 0; pi < srcMesh->material_parts.count; pi++)
        {
            ufbx_mesh_part* mesh_part = &(srcMesh->material_parts.data[pi]);
            if (mesh_part->num_triangles == 0) continue;

            // First fetch all vertices into a flat non-indexed buffer, we also need to triangulate the faces
            size_t num_indices = 0;
            for (size_t fi = 0; fi < mesh_part->num_faces; fi++)
            {
                ufbx_face face = srcMesh->faces.data[mesh_part->face_indices.data[fi]];
                size_t num_tris = ufbx_triangulate_face(tri_indices.data(), num_tri_indices, srcMesh, face);

                // Iterate through every vertex of every triangle in the triangulated result
                for (size_t vi = 0; vi < num_tris * 3; vi++)
                {
                    uint32_t ix = tri_indices[vi];
                    MeshVertex& vert = vertices[num_indices];
                    ufbx_vec3 pos = ufbx_get_vertex_vec3(&srcMesh->vertex_position, ix);
                    ufbx_vec3 normal = withNormals ? ufbx_get_vertex_vec3(&srcMesh->vertex_normal, ix) : default_v3;
                    ufbx_vec3 tangent = withTangents ? ufbx_get_vertex_vec3(&srcMesh->vertex_tangent, ix) : default_v3;
                    ufbx_vec4 color = withColors ? ufbx_get_vertex_vec4(&srcMesh->vertex_color, ix) : default_v4;
                    ufbx_vec2 uv = withUVs ? ufbx_get_vertex_vec2(&srcMesh->vertex_uv, ix) : default_v2;

                    if (skin) skin_vertices[num_indices] = mesh_skin_vertices[srcMesh->vertex_indices.data[ix]];
                    vert.position = toVec3(pos); vert.uv = toVec2(uv); vert.color = toVec4(color);
                    vert.normal = toVec3(normal); vert.normal.normalize();
                    vert.tangent = toVec3(tangent); vert.tangent.normalize();
                    vert.index = srcMesh->vertex_indices.data[ix]; num_indices++;
                }
            }

            // Optimize the flat vertex buffer into an indexed one
            ufbx_vertex_stream streams[2]; ufbx_error error;
            size_t num_streams = skin ? 2 : 1;
            streams[0].data = vertices.data();
            streams[0].vertex_count = num_indices;
            streams[0].vertex_size = sizeof(MeshVertex);
            if (skin)
            {
                streams[1].data = skin_vertices.data();
                streams[1].vertex_count = num_indices;
                streams[1].vertex_size = sizeof(SkinVertex);
            }
            
            size_t num_vertices = ufbx_generate_indices(
                streams, num_streams, indices.data(), num_indices, NULL, &error);
            if (error.type != UFBX_ERROR_NONE)
            {
                std::string desc(error.description.data, error.description.length);
                OSG_NOTICE << "[LoaderFBX] Error " << error.type << ": " << desc << "\n";
            }
            indices.resize(num_indices);

            // Handle material
            osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
            if (mesh_part->index < srcMesh->materials.count)
            {
                ufbx_material* mtl =  srcMesh->materials.data[mesh_part->index];
                if (mtl) geom->setStateSet(createMaterial(mtl));
            }

            osg::Vec3Array* va = new osg::Vec3Array(num_vertices);
            osg::Vec3Array* na = withNormals ? new osg::Vec3Array(num_vertices) : NULL;
            osg::Vec3Array* ta = withTangents ? new osg::Vec3Array(num_vertices) : NULL;
            osg::Vec4Array* ca = withColors ? new osg::Vec4Array(num_vertices) : NULL;
            osg::Vec2Array* uv = withUVs ? new osg::Vec2Array(num_vertices) : NULL;
            std::vector<unsigned int>& idx = srcMeshIndexMap[geom.get()]; idx.resize(num_vertices);
            for (size_t i = 0; i < num_vertices; ++i)
            {
                const MeshVertex& mv = vertices[i]; (*va)[i] = mv.position * matrix;
                if (withNormals) (*na)[i] = mv.normal; if (withTangents) (*ta)[i] = mv.tangent;
                if (withColors) (*ca)[i] = mv.color; if (withUVs) (*uv)[i] = mv.uv; idx[i] = mv.index;
            }
            
            geom->setName(geode->getName() + "_" + std::to_string(pi));
            geom->setUseDisplayList(false); geom->setUseVertexBufferObjects(true);
            geom->setVertexArray(va); if (withUVs) geom->setTexCoordArray(0, uv);
            if (withNormals) { geom->setNormalArray(na); geom->setNormalBinding(osg::Geometry::BIND_PER_VERTEX); }
            if (withColors) { geom->setColorArray(ca); geom->setColorBinding(osg::Geometry::BIND_PER_VERTEX); }
            if (withTangents) { geom->setVertexAttribArray(6, ta); geom->setVertexAttribBinding(6, osg::Geometry::BIND_PER_VERTEX); }

            if (num_indices < 65535)
                geom->addPrimitiveSet(new osg::DrawElementsUShort(GL_TRIANGLES, indices.begin(), indices.end()));
            else
                geom->addPrimitiveSet(new osg::DrawElementsUInt(GL_TRIANGLES, indices.begin(), indices.end()));

            if (skin)
            {
                SkinningData& sd = _skinningDataMap[geode.get()];
                std::vector<SkinningData::JointWeights>& weightList = sd.skinningDataList[geom.get()];
                weightList.resize(num_vertices);
                for (size_t i = 0; i < num_vertices; ++i)
                {
                    const SkinVertex& skv = skin_vertices[i];
                    SkinningData::JointWeights& jw = weightList[i]; jw.resize(4);
                    for (int k = 0; k < 4; ++k) { jw[k].first = skv.bone_index[k]; jw[k].second = skv.bone_weight[k]; }
                }
            }
            geode->addDrawable(geom.get());
        }  // for (size_t pi = 0; pi < srcMesh->material_parts.count; pi++)


        // Fetch blend channels from all attached blend deformers
        for (size_t di = 0; di < srcMesh->blend_deformers.count; di++)
        {
            ufbx_blend_deformer* deformer = srcMesh->blend_deformers.data[di];
            if (deformer->channels.count > 0)
            {   // Set blendshape callback for every geometries
                std::string bsName(deformer->name.data, deformer->name.length);
                for (size_t i = 0; i < geode->getNumDrawables(); ++i)
                {
                    osg::Geometry* geom = static_cast<osg::Geometry*>(geode->getDrawable(i));
                    BlendShapeAnimation* bsa = dynamic_cast<BlendShapeAnimation*>(geom->getUpdateCallback());
                    if (!bsa)
                    {
                        bsa = new BlendShapeAnimation; bsa->setName(bsName + "_BsCallback");
                        geom->setUpdateCallback(bsa);
                    }
                }
            }

            for (size_t ci = 0; ci < deformer->channels.count; ci++)
            {   // Get offsets from blend channels and apply them to the callback
                ufbx_blend_channel* chan = deformer->channels.data[ci];
                if (chan->keyframes.count == 0) continue; num_blend_shapes++;

                ufbx_blend_shape* shape = chan->keyframes.data[chan->keyframes.count - 1].shape;
                std::map<unsigned int, osg::Vec3> deltaP, deltaN;
                for (size_t i = 0; i < shape->offset_vertices.count; ++i)
                {
                    unsigned int srcIdx = shape->offset_vertices.data[i];
                    if (shape->position_offsets.count > 0) deltaP[srcIdx] = toVec3(shape->position_offsets.data[i]);
                    if (shape->normal_offsets.count > 0) deltaN[srcIdx] = toVec3(shape->normal_offsets.data[i]);
                }
                
                std::string chName(chan->name.data, chan->name.length);
                _blendShapeNames.insert(chName);
                for (size_t i = 0; i < geode->getNumDrawables(); ++i)
                {
                    osg::Geometry* geom = static_cast<osg::Geometry*>(geode->getDrawable(i));
                    std::vector<unsigned int>& idx = srcMeshIndexMap[geom]; if (idx.empty()) continue;

                    BlendShapeAnimation::BlendShapeData* bsd = new BlendShapeAnimation::BlendShapeData;
                    {
                        if (!deltaP.empty()) bsd->vertices = new osg::Vec3Array(idx.size());
                        if (!deltaN.empty()) bsd->normals = new osg::Vec3Array(idx.size());
                        for (size_t j = 0; j < idx.size(); ++j)
                        {
                            unsigned int srcID = idx[j];
                            if (deltaP.find(srcID) != deltaP.end()) (*bsd->vertices)[j] = deltaP[srcID];
                            if (deltaN.find(srcID) != deltaN.end()) (*bsd->normals)[j] = deltaN[srcID];
                        }
                    }

                    BlendShapeAnimation* bsa = dynamic_cast<BlendShapeAnimation*>(geom->getUpdateCallback());
                    if (!bsa)
                    {
                        bsa = new BlendShapeAnimation; bsa->setName(chName + "_BsCallback");
                        geom->setUpdateCallback(bsa);
                    }
                    bsd->weight = chan->weight;
                    unsigned int shapeIndex = bsa->getNumBlendShapes();
                    bsa->addBlendShapeData(bsd); bsa->registerBlendShape(chName, bsd);
                    _blendShapeTargets[chan].push_back(BlendShapeTarget(bsa, shapeIndex));
                }
            }
        }
        return geode.release();
    }

    osg::StateSet* LoaderFBX::createMaterial(ufbx_material* mtl)
    {
        if (_materials.find(mtl) == _materials.end())
        {
            osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
            ss->setName(std::string(mtl->name.data, mtl->name.length));
#if false
            std::stringstream sstream;
#define CHECK_TEX_STATE(val) if (mtl-> val .texture) sstream << " " << #val
            CHECK_TEX_STATE(pbr.base_color); CHECK_TEX_STATE(pbr.base_factor); CHECK_TEX_STATE(pbr.roughness); CHECK_TEX_STATE(pbr.metalness);
            CHECK_TEX_STATE(pbr.diffuse_roughness); CHECK_TEX_STATE(pbr.specular_factor); CHECK_TEX_STATE(pbr.specular_color);
            CHECK_TEX_STATE(pbr.specular_ior); CHECK_TEX_STATE(pbr.specular_anisotropy); CHECK_TEX_STATE(pbr.specular_rotation);
            CHECK_TEX_STATE(pbr.transmission_factor); CHECK_TEX_STATE(pbr.transmission_color); CHECK_TEX_STATE(pbr.transmission_depth);
            CHECK_TEX_STATE(pbr.transmission_scatter); CHECK_TEX_STATE(pbr.transmission_scatter_anisotropy);
            CHECK_TEX_STATE(pbr.transmission_dispersion); CHECK_TEX_STATE(pbr.transmission_roughness); CHECK_TEX_STATE(pbr.transmission_extra_roughness);
            CHECK_TEX_STATE(pbr.transmission_priority); CHECK_TEX_STATE(pbr.transmission_enable_in_aov); CHECK_TEX_STATE(pbr.subsurface_factor);
            CHECK_TEX_STATE(pbr.subsurface_color); CHECK_TEX_STATE(pbr.subsurface_radius); CHECK_TEX_STATE(pbr.subsurface_scale);
            CHECK_TEX_STATE(pbr.subsurface_anisotropy); CHECK_TEX_STATE(pbr.subsurface_tint_color); CHECK_TEX_STATE(pbr.subsurface_type);
            CHECK_TEX_STATE(pbr.sheen_factor); CHECK_TEX_STATE(pbr.sheen_color); CHECK_TEX_STATE(pbr.sheen_roughness);
            CHECK_TEX_STATE(pbr.coat_factor); CHECK_TEX_STATE(pbr.coat_color); CHECK_TEX_STATE(pbr.coat_roughness); CHECK_TEX_STATE(pbr.coat_ior);
            CHECK_TEX_STATE(pbr.coat_anisotropy); CHECK_TEX_STATE(pbr.coat_rotation); CHECK_TEX_STATE(pbr.coat_normal);
            CHECK_TEX_STATE(pbr.coat_affect_base_color); CHECK_TEX_STATE(pbr.coat_affect_base_roughness); CHECK_TEX_STATE(pbr.thin_film_factor);
            CHECK_TEX_STATE(pbr.thin_film_thickness); CHECK_TEX_STATE(pbr.thin_film_ior); CHECK_TEX_STATE(pbr.emission_factor);
            CHECK_TEX_STATE(pbr.emission_color); CHECK_TEX_STATE(pbr.opacity); CHECK_TEX_STATE(pbr.indirect_diffuse);
            CHECK_TEX_STATE(pbr.indirect_specular); CHECK_TEX_STATE(pbr.normal_map); CHECK_TEX_STATE(pbr.tangent_map);
            CHECK_TEX_STATE(pbr.displacement_map); CHECK_TEX_STATE(pbr.matte_factor); CHECK_TEX_STATE(pbr.matte_color);
            CHECK_TEX_STATE(pbr.ambient_occlusion); CHECK_TEX_STATE(pbr.glossiness); CHECK_TEX_STATE(pbr.coat_glossiness);
            CHECK_TEX_STATE(pbr.transmission_glossiness); CHECK_TEX_STATE(fbx.diffuse_factor); CHECK_TEX_STATE(fbx.diffuse_color);
            CHECK_TEX_STATE(fbx.specular_factor); CHECK_TEX_STATE(fbx.specular_color); CHECK_TEX_STATE(fbx.specular_exponent);
            CHECK_TEX_STATE(fbx.reflection_factor); CHECK_TEX_STATE(fbx.reflection_color); CHECK_TEX_STATE(fbx.transparency_factor);
            CHECK_TEX_STATE(fbx.transparency_color); CHECK_TEX_STATE(fbx.emission_factor); CHECK_TEX_STATE(fbx.emission_color);
            CHECK_TEX_STATE(fbx.ambient_factor); CHECK_TEX_STATE(fbx.ambient_color); CHECK_TEX_STATE(fbx.normal_map); CHECK_TEX_STATE(fbx.bump);
            CHECK_TEX_STATE(fbx.bump_factor); CHECK_TEX_STATE(fbx.displacement_factor); CHECK_TEX_STATE(fbx.displacement);
            CHECK_TEX_STATE(fbx.vector_displacement_factor); CHECK_TEX_STATE(fbx.vector_displacement);
            OSG_NOTICE << "[LoaderFBX] " << ss->getName() << " has textures:" << sstream.str() << "\n";
#endif
            //if (mtl->features.pbr.enabled)
            {
                osg::ref_ptr<osg::Texture> tD = applyMaterialData(&(mtl->pbr.base_color), &(mtl->pbr.base_factor));
                osg::ref_ptr<osg::Texture> tN = applyMaterialData(&(mtl->pbr.normal_map), NULL);
                osg::ref_ptr<osg::Texture> tS = applyMaterialData(&(mtl->pbr.specular_color), &(mtl->pbr.specular_factor));
                osg::ref_ptr<osg::Texture> tE = applyMaterialData(&(mtl->pbr.emission_color), &(mtl->pbr.emission_factor));
                osg::ref_ptr<osg::Texture> tORM;

                if (_usingMaterialPBR > 1 || (tN.valid() && _usingMaterialPBR > 0))
                {   // PBR materials: read and combine O-R-M
                    if (_ormTextureMap.find(mtl) == _ormTextureMap.end())
                    {
                        osg::ref_ptr<osg::Texture> tO = applyMaterialData(&(mtl->pbr.ambient_occlusion), NULL);
                        osg::ref_ptr<osg::Texture> tR = applyMaterialData(&(mtl->pbr.roughness), NULL);
                        osg::ref_ptr<osg::Texture> tM = applyMaterialData(&(mtl->pbr.metalness), NULL);
                        bool compressed = tO.valid() ? tO->getImage(0)->isCompressed() : false;

                        if (tR.valid())
                        {
                            compressed = tR->getImage(0)->isCompressed(); tORM = tR;
                            if (tM.valid()) tORM = constructOcclusionRoughnessMetallic(tORM, tM.get(), -1, -1, 0);
                            if (tO.valid()) tORM = constructOcclusionRoughnessMetallic(tORM, tO.get(), 0, -1, -1);
                        }
                        else if (tM.valid())
                        {
                            compressed = tM->getImage(0)->isCompressed(); tORM = tM;
                            if (tO.valid()) tORM = constructOcclusionRoughnessMetallic(tORM, tO.get(), 0, -1, -1);
                        }
                        else if (tO.valid()) tORM = tO;
                        
                        if (tORM.valid())
                        {
                            if (compressed)
                            {
                                if (tORM->getNumImages() > 0) tORM->setImage(0, compressImage(*tORM->getImage(0)));
                                tORM->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
                            }
                            _ormTextureMap[mtl] = tORM;
                        }
                    }
                    else tORM = _ormTextureMap[mtl];
                }

                if (tD.valid()) ss->setTextureAttributeAndModes(0, tD.get());
                if (tN.valid()) ss->setTextureAttributeAndModes(1, tN.get());
                if (tS.valid()) ss->setTextureAttributeAndModes(2, tS.get());
                if (tORM.valid()) ss->setTextureAttributeAndModes(3, tORM.get());
                if (tE.valid()) ss->setTextureAttributeAndModes(5, tE.get());
            }

            if (_usingMaterialPBR <= 0)
            {
                //if (mtl->features.opacity.enabled) ss->setRenderingHint(osg::StateSet::OPAQUE_BIN);
                //else ss->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
            }
            if (mtl->features.double_sided.enabled) ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            else ss->setMode(GL_CULL_FACE, osg::StateAttribute::ON);
#if !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GL3_AVAILABLE)
            if (_usingMaterialPBR <= 0)
            { if (mtl->features.unlit.enabled) ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF); }
#endif
            _materials[mtl] = ss;
        }
        return _materials[mtl].get();
    }

    osg::Texture* LoaderFBX::applyMaterialData(ufbx_material_map* color, ufbx_material_map* factor)
    {
        osg::ref_ptr<osg::Image> image;
        ufbx_wrap_mode wrapU = UFBX_WRAP_REPEAT, wrapV = UFBX_WRAP_REPEAT;
        if (color->texture)
        {
            std::string realName, fileName = StringAuxiliary::convertNativePath(
                std::string(color->texture->relative_filename.data, color->texture->relative_filename.length));
            if (_images.find(color->texture->file_index) != _images.end()) image = _images[color->texture->file_index];

            // Get readerwriter first
            std::string simpleFile = osgDB::getSimpleFileName(fileName), ext = osgDB::getFileExtension(fileName);
            osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension(ext);
            if (!rw) rw = osgDB::Registry::instance()->getReaderWriterForExtension("verse_image");
            if (!rw) { OSG_WARN << "[LoaderFBX] No image reading plugin found for: " << fileName << "\n"; return NULL; }

            if (!image && color->texture->content.size > 0)
            {   // Read from internal media data
                const char* ptr = (const char*)color->texture->content.data;
                std::vector<char> data(ptr, ptr + color->texture->content.size);
                std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
                stream.write((char*)data.data(), data.size());
                image = rw->readImage(stream).takeImage(); realName = "embedded media";
            }
            
            if (!color->texture->has_file) return NULL;
            if (!image)
            {   // Read from external file
                std::string fullName = StringAuxiliary::convertNativePath(
                    std::string(color->texture->absolute_filename.data, color->texture->absolute_filename.length));
                image = rw->readImage(fullName).takeImage();
                if (!image) image = rw->readImage(_workingDir + fileName).takeImage(); else realName = fullName;
                if (!image) image = rw->readImage(_workingDir + simpleFile).takeImage(); else realName = _workingDir + fileName;
                if (!image) OSG_NOTICE << "[LoaderFBX] Failed to load texture image: " << fileName << "\n";
                else realName = _workingDir + simpleFile;
            }

            wrapU = color->texture->wrap_u; wrapV = color->texture->wrap_v;
            if (image.valid())
            {
                _images[color->texture->file_index] = image;
                OSG_INFO << "[LoaderFBX] Loaded image from " << realName << std::endl;
            }
        }
        else return NULL;

        // TODO: handle factor in a more detailed way?
        if (!image)
        {
            osg::Vec4 col = color->has_value ? toColorValue(*color) : osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f);
            osg::Vec4 fac = factor ? toColorValue(*factor) : osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
            image = createDefaultImageForColor(osg::Vec4(col[0] * fac[0], col[1] * fac[1], col[2] * fac[2], col[3] * fac[3]));
        }

        osg::ref_ptr<osg::Texture2D> tex2D = new osg::Texture2D;
        tex2D->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR_MIPMAP_LINEAR);
        tex2D->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
        tex2D->setWrap(osg::Texture2D::WRAP_S, wrapU == UFBX_WRAP_REPEAT ? osg::Texture2D::REPEAT : osg::Texture2D::CLAMP);
        tex2D->setWrap(osg::Texture2D::WRAP_T, wrapV == UFBX_WRAP_REPEAT ? osg::Texture2D::REPEAT : osg::Texture2D::CLAMP);
        tex2D->setImage(image.get()); return tex2D.release();
    }

    osg::ref_ptr<osg::Group> loadFbx(const std::string& file, int pbr, bool skinning)
    {
        std::string workDir = osgDB::getFilePath(file), http = osgDB::getServerProtocol(file);
        if (!http.empty()) return NULL;
        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in)
        {
            OSG_WARN << "[LoaderFBX] file " << file << " not readable" << std::endl;
            return NULL;
        }

        osg::ref_ptr<LoaderFBX> loader = new LoaderFBX(in, workDir, pbr > 0, skinning);
        if (loader->getRoot()) loader->getRoot()->setName(file);
        return loader->getRoot();
    }

    osg::ref_ptr<osg::Group> loadFbx2(std::istream& in, const std::string& dir, int pbr, bool skinning)
    {
        osg::ref_ptr<LoaderFBX> loader = new LoaderFBX(in, dir, pbr > 0, skinning);
        return loader->getRoot();
    }

    bool loadFbxAnimation(const std::string& file, PlayerAnimation& player, const std::string& key,
                          FbxAnimationLoadReport* report, bool allowPartial)
    {
        FbxAnimationLoadReport localReport;
        FbxAnimationLoadReport& rep = report ? *report : localReport;
        rep = FbxAnimationLoadReport();

        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in)
        {
            OSG_WARN << "[LoaderFBX] Animation file not readable: " << file << std::endl;
            return false;
        }
        std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (data.empty())
        {
            OSG_WARN << "[LoaderFBX] Empty animation file: " << file << std::endl;
            return false;
        }

        ufbx_load_opts opts = createFbxLoadOptions(); ufbx_error error;
        ufbx_scene* scene = ufbx_load_memory((void*)&data[0], data.size(), &opts, &error);
        if (!scene)
        {
            std::string desc(error.description.data ? error.description.data : "",
                             error.description.length);
            OSG_WARN << "[LoaderFBX] Unable to parse animation file " << file
                     << ": " << desc << std::endl;
            return false;
        }
        struct SceneGuard
        {
            ufbx_scene* ptr;
            SceneGuard(ufbx_scene* p) : ptr(p) {}
            ~SceneGuard() { if (ptr) ufbx_free_scene(ptr); }
        } sceneGuard(scene);

        // Collect the target skeleton joints by index so animation tracks can be mapped by name
        std::vector<std::string> jointNames;
        std::vector<int> jointParents;
        const std::vector<PlayerAnimation::JointBinding>& bindings = player.getJointBindings();
        if (!bindings.empty())
        {
            jointNames.resize(bindings.size()); jointParents.resize(bindings.size());
            for (size_t i = 0; i < bindings.size(); ++i)
            { jointNames[i] = bindings[i].name; jointParents[i] = bindings[i].parent; }
        }
        else
        {
            std::vector<PlayerAnimation::ThisAndParent> joints = player.getSkeletonIndices();
            int jointCount = 0;
            for (size_t i = 0; i < joints.size(); ++i)
                jointCount = osg::maximum(jointCount, joints[i].first + 1);
            if (jointCount > 0)
            {
                jointNames.resize(jointCount); jointParents.assign(jointCount, -1);
                for (int i = 0; i < jointCount; ++i) jointNames[i] = player.getSkeletonJointName(i);
                for (size_t i = 0; i < joints.size(); ++i)
                    if (joints[i].first >= 0 && joints[i].first < jointCount)
                        jointParents[joints[i].first] = joints[i].second;
            }
        }
        if (jointNames.empty())
        {
            OSG_WARN << "[LoaderFBX] Can't load animation '" << file << "': player has no skeleton."
                     << std::endl;
            return false;
        }

        std::map<std::string, int> nameToJoint;
        for (size_t i = 0; i < jointNames.size(); ++i)
        { if (!jointNames[i].empty()) nameToJoint[jointNames[i]] = (int)i; }

        // Pick the first animation stack/layer which actually contains animated properties
        ufbx_anim_layer* layer = NULL; ufbx_anim_stack* selectedStack = NULL;
        for (size_t i = 0; i < scene->anim_stacks.count && !layer; ++i)
        {
            ufbx_anim_stack* st = scene->anim_stacks.data[i];
            for (size_t j = 0; j < st->layers.count; ++j)
            {
                if (st->layers.data[j]->anim_props.count > 0)
                { layer = st->layers.data[j]; selectedStack = st; break; }
            }
        }
        if (!layer)
        {
            OSG_WARN << "[LoaderFBX] No animation tracks found in " << file << std::endl;
            return false;
        }

        // Group node animation properties by source node
        std::map<ufbx_node*, std::vector<const ufbx_anim_prop*>> propsByNode;
        std::set<std::string> animatedNodeNames;
        for (size_t i = 0; i < layer->anim_props.count; ++i)
        {
            const ufbx_anim_prop& prop = layer->anim_props.data[i];
            if (!prop.element || prop.element->type != UFBX_ELEMENT_NODE) continue;
            ufbx_node* srcNode = (ufbx_node*)prop.element;
            propsByNode[srcNode].push_back(&prop);
            animatedNodeNames.insert(std::string(srcNode->name.data, srcNode->name.length));
        }

        // Match every animated node to a skeleton joint by name and parent hierarchy.
        // Animation-only clips exported from a rig with an extra container (for example a
        // Mixamo clip whose root "Hips" has no "Armature" parent) are accepted here and
        // converted through world-space deltas later in this function.
        std::map<ufbx_node*, int> matchedNodes;
        std::set<ufbx_node*> rootRemapNodes;
        std::set<int> animatedJoints;
        for (std::map<ufbx_node*, std::vector<const ufbx_anim_prop*>>::iterator it = propsByNode.begin();
             it != propsByNode.end(); ++it)
        {
            ufbx_node* srcNode = it->first;
            std::string nodeName(srcNode->name.data, srcNode->name.length);
            rep.numTracks++;
            std::map<std::string, int>::iterator jt = nameToJoint.find(nodeName);
            if (jt == nameToJoint.end())
            {
                rep.unmatchedBones.push_back(nodeName.empty() ? "<unnamed>" : nodeName);
                continue;
            }

            int joint = jt->second;
            int parentJoint = jointParents[joint];
            std::string parentName = (parentJoint >= 0 && parentJoint < (int)jointNames.size())
                                   ? jointNames[parentJoint] : std::string();
            std::string animParentName = srcNode->parent
                ? std::string(srcNode->parent->name.data, srcNode->parent->name.length)
                : std::string();
            if (parentName != animParentName)
            {
                bool sourceIsRoot = (!srcNode->parent || srcNode->parent == scene->root_node ||
                                     srcNode->parent->name.length == 0);
                bool targetParentAnimated = animatedNodeNames.find(parentName) != animatedNodeNames.end();
                if (sourceIsRoot && !targetParentAnimated && !parentName.empty())
                {
                    rootRemapNodes.insert(srcNode);
                }
                else
                {
                    rep.parentMismatches.push_back(nodeName + " (animation: '" + animParentName
                        + "', skeleton: '" + parentName + "')");
                    continue;
                }
            }

            matchedNodes[srcNode] = joint; animatedJoints.insert(joint);
            rep.numMatchedTracks++;
        }

        for (size_t i = 0; i < jointNames.size(); ++i)
        {
            if (!jointNames[i].empty() && animatedJoints.find((int)i) == animatedJoints.end())
                rep.unanimatedJoints.push_back(jointNames[i]);
        }

        std::string animKey = key.empty() ? osgDB::getStrippedName(file) : key;
        if (rep.hasMismatch())
        {
            OSG_WARN << "[LoaderFBX] Animation '" << animKey << "' does not match the player skeleton:\n  "
                     << rep.toString() << std::endl;
            if (!allowPartial || matchedNodes.empty()) return false;
        }
        if (matchedNodes.empty())
        {
            OSG_WARN << "[LoaderFBX] Animation '" << animKey << "' has no track matching the skeleton."
                     << std::endl;
            return false;
        }

        // Convert matched tracks into per-joint animation data, then let PlayerAnimation build it
        std::vector<PlayerAnimation::AnimationData> dataList(jointNames.size());
        std::vector<osg::Matrix> targetRestWorld;
        if (!rootRemapNodes.empty() && bindings.size() == jointNames.size())
        {
            targetRestWorld.assign(jointNames.size(), osg::Matrix::identity());
            for (size_t j = 0; j < bindings.size(); ++j)
            {
                osg::Matrix local = bindings[j].toMatrix();
                int p = bindings[j].parent;
                targetRestWorld[j] = (p >= 0 && p < (int)j) ? (local * targetRestWorld[p]) : local;
            }
        }
        ufbx_anim* anim = (selectedStack && selectedStack->anim) ? selectedStack->anim : scene->anim;
        double animT0 = selectedStack ? selectedStack->time_begin : 0.0;
        double animT1 = selectedStack ? selectedStack->time_end : 0.0;
        std::map<int, osg::Quat> previousRootRotations;
        std::function<osg::Matrix(ufbx_node*, double)> evaluateSourceWorld = [&](ufbx_node* node, double time) -> osg::Matrix
        {
            if (!node) return osg::Matrix::identity();
            osg::Matrix local;
            if (node == scene->root_node)
                local = fbxMatrixToOsg(node->node_to_parent);
            else if (anim)
                local = fbxTransformToOsg(ufbx_evaluate_transform(anim, node, time));
            else
                local = fbxMatrixToOsg(node->node_to_parent);
            return (node->parent) ? (local * evaluateSourceWorld(node->parent, time)) : local;
        };

        bool hasKeyframes = false;
        for (std::map<ufbx_node*, int>::iterator it = matchedNodes.begin();
             it != matchedNodes.end(); ++it)
        {
            int joint = it->second; ufbx_node* srcNode = it->first;
            PlayerAnimation::AnimationData& animData = dataList[joint];
            if (rootRemapNodes.find(srcNode) != rootRemapNodes.end() &&
                targetRestWorld.size() == jointNames.size())
            {
                // Root bone whose parent container is absent in the clip (e.g. Armature):
                // transfer world-space motion delta from the clip's rest pose into the target
                // parent space. This also fixes the scale difference between a cm clip root
                // and a rig whose Armature cancels the unit scale.
                osg::Matrix srcRestWorld = fbxMatrixToOsg(srcNode->node_to_world);
                osg::Matrix srcRestRot = extractRotationMatrix(srcRestWorld);
                osg::Matrix targetRestRot = extractRotationMatrix(targetRestWorld[joint]);
                int parentJoint = jointParents[joint];
                osg::Matrix targetParentRestInv = (parentJoint >= 0)
                    ? osg::Matrix::inverse(targetRestWorld[parentJoint]) : osg::Matrix::identity();

                std::set<double> keyTimes;
                const std::vector<const ufbx_anim_prop*>& props = propsByNode[srcNode];
                for (size_t i = 0; i < props.size(); ++i)
                {
                    ufbx_anim_value* av = props[i]->anim_value; if (!av) continue;
                    for (int c = 0; c < 3; ++c)
                    {
                        ufbx_anim_curve* cv = av->curves[c]; if (!cv) continue;
                        for (size_t k = 0; k < cv->keyframes.count; ++k)
                            keyTimes.insert(cv->keyframes[k].time);
                    }
                }
                if (keyTimes.empty()) { keyTimes.insert(animT0); keyTimes.insert(animT1); }
                std::vector<double> uniqueTimes;
                for (std::set<double>::iterator kt = keyTimes.begin(); kt != keyTimes.end(); ++kt)
                {
                    if (!uniqueTimes.empty() && std::fabs(*kt - uniqueTimes.back()) < 1e-5)
                        continue;
                    uniqueTimes.push_back(*kt);
                }

                for (size_t ti = 0; ti < uniqueTimes.size(); ++ti)
                {
                    double time = uniqueTimes[ti];
                    osg::Matrix srcAnimWorld = evaluateSourceWorld(srcNode, time);
                    osg::Matrix deltaRot = osg::Matrix::inverse(srcRestRot) *
                                           extractRotationMatrix(srcAnimWorld);
                    osg::Matrix targetWorldRot = targetRestRot * deltaRot;
                    osg::Quat q = rotationMatrixToQuat(targetWorldRot);
                    std::map<int, osg::Quat>::iterator prev = previousRootRotations.find(joint);
                    if (prev != previousRootRotations.end())
                    {
                        const osg::Quat& pq = prev->second;
                        if (pq.x() * q.x() + pq.y() * q.y() + pq.z() * q.z() + pq.w() * q.w() < 0.0f)
                            q = osg::Quat(-q.x(), -q.y(), -q.z(), -q.w());
                    }
                    previousRootRotations[joint] = q;

                    osg::Vec3 targetWorldPos = targetRestWorld[joint].getTrans() +
                        (srcAnimWorld.getTrans() - srcRestWorld.getTrans());
                    osg::Matrix targetWorld = osg::Matrix::rotate(q) *
                                              osg::Matrix::translate(targetWorldPos);
                    osg::Matrix localMat = targetWorld * targetParentRestInv;
                    osg::Vec3 localPos, localScale; osg::Quat localRot, so;
                    localMat.decompose(localPos, localRot, localScale, so);
                    float rotLen = localRot.length();
                    if (rotLen > 1e-8f)
                        localRot = osg::Quat(localRot.x() / rotLen, localRot.y() / rotLen,
                                             localRot.z() / rotLen, localRot.w() / rotLen);
                    else localRot = osg::Quat();
                    float t = (float)time;
                    animData._positionFrames.push_back(std::pair<float, osg::Vec3>(t, localPos));
                    animData._rotationFrames.push_back(
                        std::pair<float, osg::Vec4>(t, localRot.asVec4()));
                    animData._scaleFrames.push_back(std::pair<float, osg::Vec3>(t, localScale));
                }
                if (!animData._positionFrames.empty() || !animData._rotationFrames.empty() ||
                    !animData._scaleFrames.empty()) hasKeyframes = true;
                continue;
            }

            const std::vector<const ufbx_anim_prop*>& props = propsByNode[srcNode];
            for (size_t i = 0; i < props.size(); ++i)
                convertFbxAnimationProp(animData, *(props[i]), (int)srcNode->rotation_order);
            if (!animData._positionFrames.empty() || !animData._rotationFrames.empty() ||
                !animData._scaleFrames.empty()) hasKeyframes = true;
        }
        if (!hasKeyframes)
        {
            OSG_WARN << "[LoaderFBX] Animation '" << animKey << "' contains no usable keyframes."
                     << std::endl;
            return false;
        }

        if (!player.loadAnimation(animKey, dataList))
        {
            OSG_WARN << "[LoaderFBX] Failed to add animation '" << animKey << "' to player."
                     << std::endl;
            return false;
        }

        OSG_NOTICE << "[LoaderFBX] Loaded animation '" << animKey << "' from " << file
                   << " (" << rep.numMatchedTracks << "/" << rep.numTracks << " bones matched)"
                   << std::endl;
        return true;
    }

    bool loadFbxAnimationRetargeted(const std::string& file, PlayerAnimation& player,
                                    const std::string& key,
                                    const FbxAnimationRetargetOptions& options,
                                    FbxRetargetReport* report)
    {
        FbxRetargetReport localReport;
        FbxRetargetReport& rep = report ? *report : localReport;
        rep = FbxRetargetReport();
        std::string animKey = key.empty() ? osgDB::getStrippedName(file) : key;

        std::ifstream in(file.c_str(), std::ios::in | std::ios::binary);
        if (!in)
        {
            OSG_WARN << "[LoaderFBX] Retarget source not readable: " << file << std::endl;
            return false;
        }
        std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (data.empty())
        {
            OSG_WARN << "[LoaderFBX] Empty retarget source: " << file << std::endl;
            return false;
        }
        ufbx_load_opts opts = createFbxLoadOptions(); ufbx_error error;
        ufbx_scene* scene = ufbx_load_memory((void*)&data[0], data.size(), &opts, &error);
        if (!scene)
        {
            std::string desc(error.description.data ? error.description.data : "",
                             error.description.length);
            OSG_WARN << "[LoaderFBX] Unable to parse retarget source " << file << ": "
                     << desc << std::endl;
            return false;
        }
        struct SceneGuard
        {
            ufbx_scene* ptr;
            SceneGuard(ufbx_scene* p) : ptr(p) {}
            ~SceneGuard() { if (ptr) ufbx_free_scene(ptr); }
        } sceneGuard(scene);

        const std::vector<PlayerAnimation::JointBinding>& bindings = player.getJointBindings();
        if (bindings.empty())
        {
            OSG_WARN << "[LoaderFBX] Retarget target skeleton has no index-based bindings."
                     << std::endl; return false;
        }
        const int numJoints = (int)bindings.size();
        std::map<std::string, int> targetNameToIndex;
        for (int i = 0; i < numJoints; ++i)
            if (!bindings[(size_t)i].name.empty()) targetNameToIndex[bindings[(size_t)i].name] = i;
        int rootIndex = -1;
        if (!options.rootJoint.empty())
        {
            std::map<std::string, int>::const_iterator it = targetNameToIndex.find(options.rootJoint);
            if (it != targetNameToIndex.end()) rootIndex = it->second;
        }

        // Select the first animation stack/layer containing usable tracks
        ufbx_anim* anim = scene->anim; double tBegin = anim ? anim->time_begin : 0.0;
        double tEnd = anim ? anim->time_end : 0.0;
        bool foundAnim = false;
        for (size_t i = 0; i < scene->anim_stacks.count && !foundAnim; ++i)
        {
            ufbx_anim_stack* st = scene->anim_stacks.data[i];
            for (size_t j = 0; j < st->layers.count; ++j)
            {
                if (st->layers.data[j]->anim_props.count > 0 && st->anim)
                {
                    anim = st->anim; tBegin = st->time_begin; tEnd = st->time_end;
                    foundAnim = true; break;
                }
            }
        }
        if (!anim || tEnd - tBegin <= 1e-5)
        {
            OSG_WARN << "[LoaderFBX] Retarget source '" << animKey << "' has no animation range."
                     << std::endl; return false;
        }
        const double duration = tEnd - tBegin;

        // Flatten the source node hierarchy (topological order, root first)
        struct SrcNode { ufbx_node* node; int parent; osg::Matrix restLocal, restWorld, restRot; };
        std::vector<SrcNode> srcNodes;
        std::map<ufbx_node*, int> nodeToIndex;
        std::map<std::string, int> nameToSrc;
        std::function<void(ufbx_node*, int)> visit = [&](ufbx_node* node, int parent)
        {
            int index = (int)srcNodes.size();
            SrcNode sn; sn.node = node; sn.parent = parent;
            sn.restLocal = fbxMatrixToOsg(node->node_to_parent);
            srcNodes.push_back(sn); nodeToIndex[node] = index;
            std::string name(node->name.data ? node->name.data : "", node->name.length);
            if (!name.empty() && nameToSrc.find(name) == nameToSrc.end()) nameToSrc[name] = index;
            for (size_t i = 0; i < node->children.count; ++i)
                visit(node->children.data[i], index);
        };
        visit(scene->root_node, -1);
        for (size_t i = 0; i < srcNodes.size(); ++i)
        {
            const SrcNode& sn = srcNodes[i];
            srcNodes[i].restWorld = (sn.parent >= 0)
                ? (sn.restLocal * srcNodes[(size_t)sn.parent].restWorld) : sn.restLocal;
            srcNodes[i].restRot = extractRotationMatrix(srcNodes[i].restWorld);
        }
        rep.sourceNodes = (int)srcNodes.size();

        // Resolve target -> source mapping
        std::vector<int> targetSource((size_t)numJoints, -1);
        std::vector<int> sourcePropCounts(srcNodes.size(), 0);
        if (anim->layers.count > 0)
        {
            for (size_t l = 0; l < anim->layers.count; ++l)
            {
                const ufbx_anim_layer* layer = anim->layers.data[l];
                for (size_t k = 0; k < layer->anim_props.count; ++k)
                {
                    const ufbx_element* el = layer->anim_props.data[k].element;
                    if (!el || el->type != UFBX_ELEMENT_NODE) continue;
                    std::map<ufbx_node*, int>::const_iterator it =
                        nodeToIndex.find((ufbx_node*)el);
                    if (it != nodeToIndex.end()) sourcePropCounts[(size_t)it->second]++;
                }
            }
        }
        int mappedCount = 0;
        for (std::map<std::string, std::string>::const_iterator it = options.boneMap.begin();
             it != options.boneMap.end(); ++it)
        {
            std::map<std::string, int>::const_iterator jt = targetNameToIndex.find(it->first);
            if (jt == targetNameToIndex.end()) continue;
            std::map<std::string, int>::const_iterator st = nameToSrc.find(it->second);
            if (st == nameToSrc.end())
            {
                rep.unmatchedTargets.push_back(it->first + " -> " + it->second);
                continue;
            }
            targetSource[(size_t)jt->second] = st->second;
            if (sourcePropCounts[(size_t)st->second] == 0)
                rep.unanimatedSources.push_back(it->second);
            ++mappedCount;
        }
        rep.mappedJoints = mappedCount;
        if (mappedCount == 0)
        {
            OSG_WARN << "[LoaderFBX] Retarget '" << animKey << "' matched no bones." << std::endl;
            return false;
        }

        // Target rest poses and world rotations
        std::vector<osg::Matrix> targetRestLocal((size_t)numJoints), targetRestWorld((size_t)numJoints),
                                 targetRestLocalRot((size_t)numJoints), targetRestWorldRot((size_t)numJoints);
        for (int j = 0; j < numJoints; ++j)
        {
            const PlayerAnimation::JointBinding& b = bindings[(size_t)j];
            targetRestLocal[(size_t)j] = b.toMatrix();
            targetRestLocalRot[(size_t)j] = osg::Matrix::rotate(b.rotation);
            int p = b.parent;
            bool validParent = (p >= 0 && p < j);
            targetRestWorld[(size_t)j] = validParent
                ? (targetRestLocal[(size_t)j] * targetRestWorld[(size_t)p])
                : targetRestLocal[(size_t)j];
            targetRestWorldRot[(size_t)j] = extractRotationMatrix(targetRestWorld[(size_t)j]);
        }

        const osg::Matrix toTarget = options.sourceToTarget;
        const osg::Matrix toSource = osg::Matrix::inverse(toTarget);

        // Rest-pose alignment: build a per-joint world rotation offset K_j so that a
        // limb chain's reference aim direction matches the source rest aim direction.
        // Without this, a T-pose source played on an A-pose target over-rotates limbs
        // (e.g. lowered arms cross the torso).
        auto rotateVector = [](const osg::Vec3& v, const osg::Matrix& m) -> osg::Vec3
        {
            return osg::Vec3(v.x() * m(0, 0) + v.y() * m(1, 0) + v.z() * m(2, 0),
                             v.x() * m(0, 1) + v.y() * m(1, 1) + v.z() * m(2, 1),
                             v.x() * m(0, 2) + v.y() * m(1, 2) + v.z() * m(2, 2));
        };
        std::map<std::string, std::string> chainChildByRoot;
        for (size_t i = 0; i < options.alignmentChains.size(); ++i)
            chainChildByRoot[options.alignmentChains[i].first] = options.alignmentChains[i].second;
        std::vector<osg::Matrix> jointAlignK((size_t)numJoints, osg::Matrix::identity());
        for (int j = 0; j < numJoints; ++j)
        {
            int p = bindings[(size_t)j].parent;
            osg::Matrix inherited = (p >= 0 && p < j) ? jointAlignK[(size_t)p] : osg::Matrix::identity();
            std::map<std::string, std::string>::const_iterator ct =
                chainChildByRoot.find(bindings[(size_t)j].name);
            int s = targetSource[(size_t)j];
            if (ct != chainChildByRoot.end() && s >= 0)
            {
                std::map<std::string, int>::const_iterator childIt = targetNameToIndex.find(ct->second);
                if (childIt != targetNameToIndex.end())
                {
                    int child = childIt->second;
                    osg::Vec3 targetDir = targetRestWorld[(size_t)child].getTrans()
                                        - targetRestWorld[(size_t)j].getTrans();
                    osg::Vec3 sourceAxis = options.sourceAimAxis;
                    osg::Vec3 sourceDir = osg::Vec3(
                        sourceAxis.x() * srcNodes[(size_t)s].restRot(0, 0) +
                        sourceAxis.y() * srcNodes[(size_t)s].restRot(1, 0) +
                        sourceAxis.z() * srcNodes[(size_t)s].restRot(2, 0),
                        sourceAxis.x() * srcNodes[(size_t)s].restRot(0, 1) +
                        sourceAxis.y() * srcNodes[(size_t)s].restRot(1, 1) +
                        sourceAxis.z() * srcNodes[(size_t)s].restRot(2, 1),
                        sourceAxis.x() * srcNodes[(size_t)s].restRot(0, 2) +
                        sourceAxis.y() * srcNodes[(size_t)s].restRot(1, 2) +
                        sourceAxis.z() * srcNodes[(size_t)s].restRot(2, 2));
                    sourceDir = rotateVector(sourceDir, toTarget);
                    if (targetDir.normalize() && sourceDir.normalize())
                    {
                        osg::Quat align; align.makeRotate(targetDir, sourceDir);
                        inherited = osg::Matrix::rotate(align);
                    }
                }
            }
            jointAlignK[(size_t)j] = inherited;
        }

        int rootSource = (rootIndex >= 0) ? targetSource[(size_t)rootIndex] : -1;
        float rootScale = options.rootMotionScale;
        if (rootSource >= 0 && rootScale <= 0.0f)
        {
            osg::Vec3 srcRestT = srcNodes[(size_t)rootSource].restWorld.getTrans() * toTarget;
            float targetH = targetRestWorld[(size_t)rootIndex].getTrans().y();
            rootScale = (std::fabs(srcRestT.y()) > 1e-4f && std::fabs(targetH) > 1e-4f)
                      ? (targetH / srcRestT.y()) : 1.0f;
            if (!(rootScale > 0.0f) || !std::isfinite(rootScale)) rootScale = 1.0f;
        }
        if (rootScale <= 0.0f) rootScale = 1.0f;
        rep.rootMotionScale = rootScale;

        int sampleCount = std::max(1, (int)std::ceil(duration * std::max(1.0, options.sampleRate)));
        rep.sampleCount = sampleCount + 1;
        rep.duration = duration;

        std::vector<PlayerAnimation::AnimationData> dataList((size_t)numJoints);
        std::vector<osg::Matrix> srcWorld(srcNodes.size()), targetWorldRot((size_t)numJoints);
        std::vector<osg::Quat> previousQuat((size_t)numJoints);
        std::vector<bool> previousValid((size_t)numJoints, false);
        osg::Matrix identity = osg::Matrix::identity();

        for (int sample = 0; sample <= sampleCount; ++sample)
        {
            float localTime = (float)(duration * sample / sampleCount);
            double sourceTime = tBegin + duration * sample / sampleCount;

            for (size_t i = 0; i < srcNodes.size(); ++i)
            {
                const SrcNode& sn = srcNodes[i];
                osg::Matrix local = sn.restLocal;
                if (sn.parent >= 0 && sn.node != scene->root_node)
                {
                    ufbx_transform tr = ufbx_evaluate_transform(anim, sn.node, sourceTime);
                    local = fbxTransformToOsg(tr);
                }
                srcWorld[i] = (sn.parent >= 0) ? (local * srcWorld[(size_t)sn.parent]) : local;
            }

            for (int j = 0; j < numJoints; ++j)
            {
                int p = bindings[(size_t)j].parent;
                const osg::Matrix& parentWorld = (p >= 0 && p < j) ? targetWorldRot[(size_t)p] : identity;
                int s = targetSource[(size_t)j];
                if (s >= 0)
                {
                    osg::Matrix srcRot = extractRotationMatrix(srcWorld[(size_t)s]);
                    osg::Matrix delta = osg::Matrix::inverse(srcNodes[(size_t)s].restRot) * srcRot;
                    osg::Matrix deltaT = toSource * delta * toTarget;
                    targetWorldRot[(size_t)j] =
                        (targetRestWorldRot[(size_t)j] * jointAlignK[(size_t)j]) * deltaT;
                    osg::Matrix localRot = targetWorldRot[(size_t)j] * osg::Matrix::inverse(parentWorld);
                    osg::Quat q = rotationMatrixToQuat(localRot);
                    if (previousValid[(size_t)j])
                    {
                        const osg::Quat& pq = previousQuat[(size_t)j];
                        if (pq.x() * q.x() + pq.y() * q.y() + pq.z() * q.z() + pq.w() * q.w() < 0.0f)
                            q = osg::Quat(-q.x(), -q.y(), -q.z(), -q.w());
                    }
                    previousQuat[(size_t)j] = q; previousValid[(size_t)j] = true;
                    dataList[(size_t)j]._rotationFrames.push_back(
                        std::pair<float, osg::Vec4>(localTime, q.asVec4()));
                }
                else
                {
                    targetWorldRot[(size_t)j] = targetRestLocalRot[(size_t)j] * parentWorld;
                }
            }

            if (rootIndex >= 0 && rootSource >= 0)
            {
                osg::Vec3 deltaS = srcWorld[(size_t)rootSource].getTrans()
                                 - srcNodes[(size_t)rootSource].restWorld.getTrans();
                osg::Vec3 deltaT = (deltaS * toTarget) * rootScale;
                if (!options.includeHorizontalRootMotion) { deltaT.x() = 0.0f; deltaT.z() = 0.0f; }
                if (!options.includeVerticalRootMotion) deltaT.y() = 0.0f;
                int rp = bindings[(size_t)rootIndex].parent;
                const osg::Matrix& parentWorld = (rp >= 0 && rp < rootIndex)
                                               ? targetWorldRot[(size_t)rp] : identity;
                osg::Vec3 localDelta = deltaT * osg::Matrix::inverse(parentWorld);
                osg::Vec3 localTrans = bindings[(size_t)rootIndex].translation + localDelta;
                dataList[(size_t)rootIndex]._positionFrames.push_back(
                    std::pair<float, osg::Vec3>(localTime, localTrans));
                if (sample == 0) rep.targetRootRest = localTrans;
                if (sample == sampleCount) rep.targetRootEnd = localTrans;
            }
        }

        if (!player.loadAnimation(animKey, dataList))
        {
            OSG_WARN << "[LoaderFBX] Failed to add retargeted animation '" << animKey
                     << "' to player." << std::endl; return false;
        }
        OSG_NOTICE << "[LoaderFBX] Retargeted animation '" << animKey << "' from " << file
                   << " (" << mappedCount << " joints mapped, " << rep.sampleCount
                   << " samples, " << duration << "s, root scale " << rootScale << ")"
                   << std::endl;
        if (!rep.unmatchedTargets.empty())
        {
            std::ostringstream ss;
            for (size_t i = 0; i < rep.unmatchedTargets.size(); ++i)
                ss << (i == 0 ? "" : ", ") << rep.unmatchedTargets[i];
            OSG_WARN << "[LoaderFBX] Unresolved target mappings: " << ss.str() << std::endl;
        }
        return true;
    }
}
