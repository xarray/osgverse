#include "SculptUI.h"
#include "MhrAsset.h"
#include "MhrCorrectives.h"
#include "MhrMaterials.h"
#include "ProjectState.h"
#include <animation/PlayerAnimation.h>
#include <ui/ImGuiComponents.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace humansculpt
{
    void SculptUI::runInternal(osgVerse::ImGuiManager* manager)
    {
        draw();
    }

    bool SculptUI::presetCombo(const char* label, const std::string& current,
                               const std::vector<std::string>& names, std::string& chosen)
    {
        bool selected = false;
        if (ImGui::BeginCombo(label, current.c_str()))
        {
            for (size_t i = 0; i < names.size(); ++i)
            {
                bool isSelected = (names[i] == current);
                if (ImGui::Selectable(names[i].c_str(), isSelected))
                {
                    chosen = names[i]; selected = true;
                }
                if (isSelected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        return selected;
    }

    void SculptUI::sliderRow(const std::string& id, const char* label, float& value,
                             float minValue, float maxValue, float step, bool isInt,
                             std::function<void(float)> onChanged)
    {
        ImGui::PushID(id.c_str());
        float v = value;
        bool changed = isInt
            ? ImGui::SliderFloat("##v", &v, minValue, maxValue, "%.0f")
            : ImGui::SliderFloat("##v", &v, minValue, maxValue, "%.2f");
        if (ImGui::IsItemActivated() && _ctx.pushUndo) _ctx.pushUndo();
        if (changed)
        {
            value = v;
            if (onChanged) onChanged(value);
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(label);
        ImGui::PopID();
    }

    void SculptUI::drawHeader()
    {
        SculptUIContext& c = _ctx;
        if (c.asset)
        {
            ImGui::Text("Meta MHR v1.2.2 LOD0  |  %d verts  |  %d joints",
                        c.asset->vertexCount, c.asset->jointCount);
        }
        if (c.state)
        {
            osg::BoundingBox bb = c.deformer ? c.deformer->computeBounds() : osg::BoundingBox();
            ImGui::Text("Body: %s   Face: %s   Expr: %s", c.state->body.preset.c_str(),
                        c.state->face.preset.c_str(), c.state->expressionPreset.c_str());
            if (c.deformer)
                ImGui::Text("Deform %.2f ms (avg %.2f)  |  height %.3f m",
                            c.deformer->getLastUpdateMs(), c.deformer->getAverageUpdateMs(),
                            bb.yMax() - bb.yMin());
        }
        bool canU = c.canUndo && c.canUndo();
        bool canR = c.canRedo && c.canRedo();
        if (!canU) ImGui::BeginDisabled();
        if (ImGui::Button("Undo")) { if (c.undo) c.undo(); }
        if (!canU) ImGui::EndDisabled();
        ImGui::SameLine();
        if (!canR) ImGui::BeginDisabled();
        if (ImGui::Button("Redo")) { if (c.redo) c.redo(); }
        if (!canR) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Reset view")) { if (c.resetCamera) c.resetCamera(); }
        if (ImGui::Button("Frame face") && c.frameFaceCamera) c.frameFaceCamera();
        ImGui::SameLine();
        if (c.uiMode)
            ImGui::TextDisabled("Keyboard mode: %s (Tab)", *c.uiMode ? "Face" : "Body");
        if (c.projectPath)
            ImGui::TextDisabled("Project: %s", c.projectPath->empty() ? "(none)" : c.projectPath->c_str());
        if (c.deformer && c.deformer->hasPoseCorrectiveOffsets())
            ImGui::TextDisabled("Pose correctives: active");
        ImGui::Separator();
    }

    void SculptUI::drawBodyTab()
    {
        SculptUIContext& c = _ctx;
        if (!c.state) return;
        ProjectState& st = *c.state;
        std::vector<std::string> presets = BodyParameters::presetNames();
        std::string chosen;
        ImGui::SetNextItemWidth(170.0f);
        if (presetCombo("Preset##body", st.body.preset, presets, chosen))
        {
            ProjectState next = st;
            if (next.body.applyPreset(chosen))
            {
                next.body.seed = st.body.seed; next.body.selected = st.body.selected;
                if (c.commitState) c.commitState(next);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Random") && c.randomBody) c.randomBody();
        ImGui::TextDisabled("Seed %u   sliders %d", st.body.seed, (int)st.body.values.size());
        if (!st.body.blend.empty())
        {
            std::string blend;
            for (size_t i = 0; i < st.body.blend.size(); ++i)
            {
                char buf[64]; std::snprintf(buf, sizeof(buf), "%s%s:%.2f",
                                            i ? ", " : "", st.body.blend[i].first.c_str(),
                                            st.body.blend[i].second);
                blend += buf;
            }
            ImGui::TextDisabled("Blend: %s", blend.c_str());
        }
        ImGui::Separator();
        const std::vector<BodySliderDef>& defs = BodyParameters::definitions();
        ImGui::BeginChild("body_scroll", ImVec2(0.0f, 0.0f), true);
        std::string lastGroup;
        for (int i = 0; i < (int)defs.size() && i < (int)st.body.values.size(); ++i)
        {
            const BodySliderDef& d = defs[(size_t)i];
            if (d.group != lastGroup)
            {
                if (!lastGroup.empty()) ImGui::Spacing();
                bool open = ImGui::CollapsingHeader((d.group + "##bodygrp").c_str(),
                                                    d.group != "Detail"
                                                     ? ImGuiTreeNodeFlags_DefaultOpen : 0);
                lastGroup = d.group;
                if (!open) { while (i + 1 < (int)defs.size() && defs[(size_t)(i + 1)].group == lastGroup) ++i; continue; }
            }
            bool isInt = std::fabs(d.step - 1.0f) < 1e-5f;
            sliderRow(d.id, d.label.c_str(), st.body.values[(size_t)i], d.minValue, d.maxValue,
                      d.step, isInt, [&](float v)
            {
                st.body.setValue(i, v);
                st.body.preset = "custom"; st.body.blend.clear();
                st.body.selected = i;
                if (c.applyState) c.applyState();
            });
        }
        ImGui::EndChild();
    }

    void SculptUI::drawFaceTab()
    {
        SculptUIContext& c = _ctx;
        if (!c.state) return;
        ProjectState& st = *c.state;
        std::vector<std::string> presets = facePresetNames();
        std::string chosen;
        ImGui::SetNextItemWidth(170.0f);
        if (presetCombo("Face preset", st.face.preset, presets, chosen))
        {
            ProjectState next = st;
            if (next.face.applyPreset(chosen))
            {
                next.face.selected = st.face.selected;
                if (c.commitState) c.commitState(next);
            }
        }
        const std::vector<FaceExpressionDef>& exprs = faceExpressionDefs();
        if (!exprs.empty())
        {
            std::string current = st.expressionPreset;
            ImGui::SetNextItemWidth(170.0f);
            if (ImGui::BeginCombo("Expression", current.c_str()))
            {
                for (size_t i = 0; i < exprs.size(); ++i)
                {
                    bool isSel = (exprs[i].id == current);
                    if (ImGui::Selectable(exprs[i].id.c_str(), isSel))
                    {
                        ProjectState next = st;
                        next.expressionPreset = exprs[i].id;
                        if (c.commitState) c.commitState(next);
                    }
                    if (isSel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }
        if (ImGui::Button("Clear face sculpt"))
        {
            ProjectState next = st;
            next.sculpt.clearAll();
            if (c.commitState) c.commitState(next);
        }
        ImGui::SameLine();
        if (c.showLandmarks && ImGui::Checkbox("Markers", c.showLandmarks) && c.updateLandmarks)
            c.updateLandmarks();
        ImGui::SameLine();
        bool sym = st.sculpt.symmetry;
        if (ImGui::Checkbox("Symmetry", &sym))
        {
            if (c.pushUndo) c.pushUndo();
            st.sculpt.symmetry = sym;
            if (c.applyState) c.applyState();
        }
        float smooth = st.sculpt.smoothing;
        bool smoothChanged = ImGui::SliderFloat("Smoothing", &smooth, 0.0f, 1.0f, "%.2f");
        if (ImGui::IsItemActivated() && c.pushUndo) c.pushUndo();
        if (smoothChanged)
        {
            st.sculpt.smoothing = std::max(0.0f, std::min(1.0f, smooth));
            if (c.applyState) c.applyState();
        }
        ImGui::TextDisabled("Precision edits: %d", (int)st.sculpt.precisionEdits.size());

        const std::vector<FaceLandmarkDef>& lms = faceLandmarks();
        if (!lms.empty() && c.selectedLandmark)
        {
            int sel = std::max(0, std::min((int)lms.size() - 1, *c.selectedLandmark));
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::BeginCombo("Landmark", lms[(size_t)sel].label.c_str()))
            {
                for (int i = 0; i < (int)lms.size(); ++i)
                {
                    if (ImGui::Selectable(lms[(size_t)i].label.c_str(), i == sel))
                    {
                        *c.selectedLandmark = i;
                        if (c.refreshHud) c.refreshHud();
                        if (c.updateLandmarks) c.updateLandmarks();
                    }
                }
                ImGui::EndCombo();
            }
            st.sculpt.ensureSize();
            bool pinned = sel < (int)st.sculpt.pinned.size() && st.sculpt.pinned[(size_t)sel] != 0;
            if (ImGui::Checkbox("Pin landmark", &pinned))
            {
                ProjectState next = st;
                next.sculpt.ensureSize();
                next.sculpt.pinned[(size_t)sel] = pinned ? 1 : 0;
                int mirror = next.sculpt.mirrorOf(sel);
                if (next.sculpt.symmetry && mirror != sel && mirror >= 0 && mirror < (int)lms.size())
                    next.sculpt.pinned[(size_t)mirror] = pinned ? 1 : 0;
                *c.selectedLandmark = sel;
                if (c.commitState) c.commitState(next);
            }
            ImGui::SameLine();
            if (ImGui::Button("Clear landmark"))
            {
                ProjectState next = st;
                next.sculpt.clearLandmark(sel);
                *c.selectedLandmark = sel;
                if (c.commitState) c.commitState(next);
            }
            ImGui::SameLine();
            if (ImGui::Button("Frame face") && c.frameFaceCamera) c.frameFaceCamera();
        }
        ImGui::Separator();
        const std::vector<FaceSliderDef>& defs = faceSliderDefs();
        ImGui::BeginChild("face_scroll", ImVec2(0.0f, 0.0f), true);
        std::string lastGroup;
        for (int i = 0; i < (int)defs.size() && i < (int)st.face.values.size(); ++i)
        {
            const FaceSliderDef& d = defs[(size_t)i];
            if (d.group != lastGroup)
            {
                if (!lastGroup.empty()) ImGui::Spacing();
                bool open = ImGui::CollapsingHeader((d.group + "##facegrp").c_str(),
                                                    ImGuiTreeNodeFlags_DefaultOpen);
                lastGroup = d.group;
                if (!open) { while (i + 1 < (int)defs.size() && defs[(size_t)(i + 1)].group == lastGroup) ++i; continue; }
            }
            sliderRow(d.id, d.label.c_str(), st.face.values[(size_t)i], d.minValue, d.maxValue,
                      d.step, false, [&](float v)
            {
                st.face.setValue(i, v);
                st.face.preset = "custom"; st.face.blend.clear();
                st.face.selected = i;
                if (c.applyState) c.applyState();
            });
        }
        ImGui::EndChild();
    }

    void SculptUI::drawAnimationTab()
    {
        SculptUIContext& c = _ctx;
        if (!c.animClips || !c.player) return;
        const std::vector<std::string>& clips = *c.animClips;
        int cur = c.animCurrent ? *c.animCurrent : -1;
        ImGui::SetNextItemWidth(220.0f);
        if (ImGui::BeginCombo("Clip", cur >= 0 && cur < (int)clips.size()
                                         ? clips[(size_t)cur].c_str() : "(none)"))
        {
            for (int i = 0; i < (int)clips.size(); ++i)
            {
                bool sel = (i == cur);
                if (ImGui::Selectable(clips[(size_t)i].c_str(), sel) && c.loadClip)
                    c.loadClip(i, 0.0f, false);
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("Clip dir: %s", (c.animDir && !c.animDir->empty())
                                             ? c.animDir->c_str() : "(not found)");
        cur = c.animCurrent ? *c.animCurrent : -1;
        if (cur >= 0 && cur < (int)clips.size())
        {
            const std::string& key = clips[(size_t)cur];
            bool paused = c.animPaused ? *c.animPaused : true;
            if (ImGui::Button(paused ? "Play" : "Pause"))
            {
                if (c.setPaused) c.setPaused(!paused);
            }
            ImGui::SameLine();
            if (ImGui::Button("Restart") && c.seekClip) { c.seekClip(0.0f); }
            ImGui::SameLine();
            if (ImGui::Button("Previous")) { int prev = (cur + (int)clips.size() - 1) % (int)clips.size();
                if (c.loadClip) c.loadClip(prev, 0.0f, false); }
            ImGui::SameLine();
            if (ImGui::Button("Next")) { int next = (cur + 1) % (int)clips.size();
                if (c.loadClip) c.loadClip(next, 0.0f, false); }
            float duration = c.player->getDuration(key);
            float ratio = c.player->getTimeRatio(key); if (ratio < 0.0f) ratio = 0.0f;
            float t = ratio * duration;
            if (duration > 1e-4f && ImGui::SliderFloat("Time", &t, 0.0f, duration, "%.2f s"))
            {
                if (c.seekClip) c.seekClip(t / duration);
            }
            ImGui::Text("State: %s   %.2f / %.2f s   speed %.2fx   %s",
                        paused ? "PAUSED" : "PLAYING", t, duration,
                        c.animSpeed ? *c.animSpeed : 1.0f,
                        (c.animRootMotion && *c.animRootMotion) ? "root motion" : "in-place");
            float speed = c.animSpeed ? *c.animSpeed : 1.0f;
            if (ImGui::SliderFloat("Speed", &speed, 0.1f, 2.5f, "%.2fx"))
            {
                if (c.animSpeed) *c.animSpeed = speed;
                if (c.setSpeed) c.setSpeed(speed);
            }
            bool root = c.animRootMotion ? *c.animRootMotion : false;
            if (ImGui::Checkbox("Horizontal root motion", &root) && c.setRootMotion)
                c.setRootMotion(root);
        }
        else ImGui::TextDisabled("No animation loaded. Select a clip above or press G.");
        ImGui::Separator();
        bool loaded = c.poseCorrectivesLoaded ? *c.poseCorrectivesLoaded : false;
        bool enabled = c.poseCorrectivesEnabled ? *c.poseCorrectivesEnabled : false;
        if (!loaded) ImGui::BeginDisabled();
        if (ImGui::Checkbox("Pose correctives", &enabled) && c.setPoseCorrectives)
            c.setPoseCorrectives(enabled);
        if (!loaded) ImGui::EndDisabled();
        if (c.correctives && loaded)
        {
            ImGui::TextDisabled("hidden %d, supports %d, quant err %.3f mm",
                                c.correctives->getHiddenCount(), c.correctives->getSupportCount(),
                                c.correctives->getQuantMaxErrorMm());
            ImGui::TextDisabled("load %.0f ms, eval avg %.1f ms (last %.1f ms), %s",
                                c.correctives->getLoadMs(), c.correctives->getAverageEvalMs(),
                                c.correctives->getLastEvalMs(), enabled ? "ON" : "OFF");
        }
        else ImGui::TextDisabled("Correctives archive unavailable.");
    }

    void SculptUI::drawAppearanceTab()
    {
        SculptUIContext& c = _ctx;
        const char* modes[] = { "Clay (fixed pipeline)", "Skin PBR (textured)", "Wireframe" };
        int mode = c.renderMode ? *c.renderMode : 0;
        if (ImGui::Combo("Shading", &mode, modes, 3))
        {
            if (c.renderMode) *c.renderMode = mode;
            if (c.applyRenderMode) c.applyRenderMode();
        }
        if (c.materials && c.materials->isLoaded())
        {
            ImGui::Text("Compressed textures: %d WebP files, %.2f MB",
                        c.materials->getTextureCount(), c.materials->getTotalTextureMegabytes());
            ImGui::TextDisabled("Directory: %s", c.materials->getDirectory().c_str());
            ImGui::Spacing();
            const char* names[5] = { "skin_albedo.webp", "skin_normal.webp", "skin_orm.webp",
                                     "eye_albedo.webp", "teeth_albedo.webp" };
            const int kinds[5] = { MHR_MATERIAL_SKIN, MHR_MATERIAL_SKIN, MHR_MATERIAL_SKIN,
                                   MHR_MATERIAL_EYE, MHR_MATERIAL_TEETH };
            const int slots[5] = { 0, 1, 2, 0, 0 };
            for (int i = 0; i < 5; ++i)
            {
                osg::Texture2D* tex = c.materials->getTexture(kinds[i], slots[i]);
                osg::Image* img = tex ? tex->getImage() : NULL;
                ImGui::BulletText("%s  %dx%d", names[i], img ? img->s() : 0, img ? img->t() : 0);
            }
            ImGui::Spacing();
            ImGui::TextWrapped("Skin PBR uses screen-space tangent normal mapping, ORM "
                               "(AO/roughness/metallic) and wrap lighting. Eye and teeth "
                               "textures are loaded and ready; the MHR LOD0 body mesh has no "
                               "separate eyeball/teeth geometry yet.");
        }
        else ImGui::TextDisabled("No compressed textures loaded (clay fallback).");
    }

    void SculptUI::drawExportTab()
    {
        SculptUIContext& c = _ctx;
        if (c.exportPrefix)
        {
            char buffer[512];
            std::snprintf(buffer, sizeof(buffer), "%s", c.exportPrefix->c_str());
            if (ImGui::InputText("Prefix", buffer, sizeof(buffer)))
                *c.exportPrefix = buffer;
        }
        if (c.exportFormats)
        {
            static const char* names[5] = { "glb", "obj", "osgb", "osgt", "project" };
            for (int i = 0; i < 5; ++i) ImGui::Checkbox(names[i], &c.exportFormats[i]);
        }
        if (ImGui::Button("Export character") && c.exportPrefix && c.exportFormats && c.exportAction)
        {
            std::vector<std::string> formats;
            static const char* names[5] = { "glb", "obj", "osgb", "osgt", "project" };
            for (int i = 0; i < 5; ++i) if (c.exportFormats[i]) formats.push_back(names[i]);
            std::string err;
            bool ok = formats.empty() ? false : c.exportAction(*c.exportPrefix, formats, &err);
            _exportOk = ok ? 1 : 0;
            _exportMessage = ok ? ("Exported " + std::to_string(formats.size()) +
                                   " format(s) to '" + *c.exportPrefix + "'")
                                : ("Export failed: " + (err.empty() ? "no formats selected" : err));
            _exportStatusShown = true;
        }
        if (_exportStatusShown)
        {
            if (_exportOk > 0) ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.55f, 1.0f), "%s", _exportMessage.c_str());
            else ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", _exportMessage.c_str());
        }
        ImGui::Separator();
        if (c.projectPath)
            ImGui::TextWrapped("Project JSON: %s", c.projectPath->empty() ? "(none)" : c.projectPath->c_str());
        if (ImGui::Button("Save project") && c.saveProject) c.saveProject();
        ImGui::Spacing();
        ImGui::TextDisabled("Keys: Tab body/face | Space play/pause | G next clip | T root motion\n"
                            "      Ctrl+Z/Y undo/redo | R reset view | Esc quit");
    }

    void SculptUI::draw()
    {
        SculptUIContext& c = _ctx;
        if (!c.state) return;
        ImGuiIO& io = ImGui::GetIO();
        float width = std::min(390.0f, std::max(260.0f, io.DisplaySize.x - 24.0f));
        float height = std::min(790.0f, std::max(320.0f, io.DisplaySize.y - 24.0f));
        ImGui::SetNextWindowPos(ImVec2(12.0f, 12.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_FirstUseEver);
        ImGui::Begin("Game_HumanSculpt", NULL, ImGuiWindowFlags_NoCollapse);
        drawHeader();
        if (ImGui::BeginTabBar("##sculpt_tabs"))
        {
            if (ImGui::BeginTabItem("Body")) { drawBodyTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Face")) { drawFaceTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Animation")) { drawAnimationTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Appearance")) { drawAppearanceTab(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Export")) { drawExportTab(); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
        ImGui::End();
    }
}
