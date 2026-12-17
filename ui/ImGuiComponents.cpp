#include "ImGuiComponents.h"
#include <imgui/imgui_internal.h>
#include <imgui/imgui-knobs.h>
#include <cstring>
using namespace osgVerse;

std::string ImGuiComponentBase::TR(const std::string& s)
{
    // TODO
    return s;
}

void ImGuiComponentBase::setWidth(float width, bool fromLeft)
{
    if (width == 0.0f) width = FLT_MAX;
    if (!fromLeft) width = -width;
    ImGui::SetNextItemWidth(width);
}

void ImGuiComponentBase::adjustLine(bool newLine, bool sep, float indentX, float indentY)
{
    if (indentX > 0.0f && indentY > 0.0f)
        ImGui::Dummy(ImVec2(indentX, indentY));
    else if (newLine)
    {
        if (indentX > 0.0f) ImGui::Indent(indentX);
        else if (indentX < 0.0f) ImGui::Unindent(-indentX);
        else ImGui::Spacing();
    }
    else
        ImGui::SameLine(indentX);
    if (sep) ImGui::Separator();
}

void ImGuiComponentBase::showTooltip(const std::string& desc, const std::string& t, float wrapPos)
{
    ImGui::SameLine(); ImGui::TextDisabled("%s", TR(t).c_str());
    if (ImGui::IsItemHovered())
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * wrapPos);
        ImGui::TextUnformatted(desc.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void ImGuiComponentBase::registerFileDialog(
    FileDialogCallback cb, const std::string& name, const std::string& title, bool modal,
    const std::string& dir, const std::string& filters)
{
    /*ImGuiFileDialogFlags flags = (modal ? ImGuiFileDialogFlags_Modal : 0);
    ImGuiFileDialog::Instance()->OpenDialog(  // FIXME: more options
        name, title, filters.c_str(), dir, 1, NULL,
        flags | ImGuiFileDialogFlags_DisableCreateDirectoryButton);
    s_fileDialogRunner.name = name; s_fileDialogRunner.callback = cb;*/
}

bool ImGuiComponentBase::showFileDialog(std::string& result)
{
    /*if (s_fileDialogRunner.name.empty()) return false;
    if (ImGuiFileDialog::Instance()->Display(s_fileDialogRunner.name))
    {
        if (ImGuiFileDialog::Instance()->IsOk())
            result = ImGuiFileDialog::Instance()->GetFilePathName();
        ImGuiFileDialog::Instance()->Close();
        if (!result.empty() && s_fileDialogRunner.callback)
            s_fileDialogRunner.callback(result);
        s_fileDialogRunner.name = ""; return true;
    }*/
    return false;
}

void ImGuiComponentBase::registerConfirmDialog(
    ConfirmDialogCallback cb, const std::string& name, const std::string& title, bool modal,
    const std::string& btn0, const std::string& btn1)
{
    s_confirmDialogRunner.name = name; s_confirmDialogRunner.title = title;
    s_confirmDialogRunner.btn0 = btn0; s_confirmDialogRunner.btn1 = btn1;
    s_confirmDialogRunner.modal = modal; s_confirmDialogRunner.init = true;
    s_confirmDialogRunner.callback = cb;
}

bool ImGuiComponentBase::showConfirmDialog(bool& result)
{
    bool displayed = false, closed = false;
    if (s_confirmDialogRunner.name.empty()) return false;
    else if (s_confirmDialogRunner.init)
    {
        ImGui::OpenPopup(s_confirmDialogRunner.name.c_str());
        s_confirmDialogRunner.init = false;
    }

    if (s_confirmDialogRunner.modal)
        displayed = ImGui::BeginPopupModal(s_confirmDialogRunner.name.c_str(),
                                           NULL, ImGuiWindowFlags_AlwaysAutoResize);
    else
        displayed = ImGui::BeginPopup(s_confirmDialogRunner.name.c_str(), ImGuiWindowFlags_AlwaysAutoResize);

    if (displayed)
    {
        ImGui::Text("%s", s_confirmDialogRunner.title.c_str()); ImGui::Separator();
        if (ImGui::Button(s_confirmDialogRunner.btn0.c_str(), ImVec2(120, 0)))
        { ImGui::CloseCurrentPopup(); result = true; closed = true; }
        
        if (!s_confirmDialogRunner.btn0.empty())
        {
            ImGui::SetItemDefaultFocus(); ImGui::SameLine();
            if (ImGui::Button(s_confirmDialogRunner.btn1.c_str(), ImVec2(120, 0)))
            { ImGui::CloseCurrentPopup(); result = false; closed = true; }
        }

        if (closed)
        {
            if (s_confirmDialogRunner.callback) s_confirmDialogRunner.callback(result);
            s_confirmDialogRunner.name = "";
        }
        ImGui::EndPopup();
    }
    return closed;
}

void ImGuiComponentBase::registerInputDialog(
    InputDialogCallback cb, const std::string& name, const std::string& title,
    const std::string& defaultText, bool modal,
    const std::string& btn0, const std::string& btn1)
{
    s_inputDialogRunner.name = name; s_inputDialogRunner.title = title;
    s_inputDialogRunner.btn0 = btn0; s_inputDialogRunner.btn1 = btn1;
    s_inputDialogRunner.value = defaultText; s_inputDialogRunner.modal = modal;
    s_inputDialogRunner.init = true; s_inputDialogRunner.callback = cb;
}

bool ImGuiComponentBase::showInputDialog(bool& confirmed)
{
    bool displayed = false, closed = false;
    if (s_inputDialogRunner.name.empty()) return false;
    else if (s_inputDialogRunner.init)
    {
        ImGui::OpenPopup(s_inputDialogRunner.name.c_str());
        s_inputDialogRunner.init = false;
    }

    if (s_inputDialogRunner.modal)
        displayed = ImGui::BeginPopupModal(s_inputDialogRunner.name.c_str(),
                                           NULL, ImGuiWindowFlags_AlwaysAutoResize);
    else
        displayed = ImGui::BeginPopup(s_inputDialogRunner.name.c_str(), ImGuiWindowFlags_AlwaysAutoResize);

    if (displayed)
    {
        ImGui::Text("%s", s_inputDialogRunner.title.c_str()); ImGui::Separator();
        char buffer[512] = { 0 };
        strncpy(buffer, s_inputDialogRunner.value.c_str(), sizeof(buffer) - 1);
        ImGui::SetNextItemWidth(320.0f);
        bool enter = false;
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        if (ImGui::InputText("##input", buffer, sizeof(buffer),
                             ImGuiInputTextFlags_EnterReturnsTrue))
            enter = true;
        s_inputDialogRunner.value = buffer;

        if (enter || ImGui::Button(s_inputDialogRunner.btn0.c_str(), ImVec2(120, 0)))
        {
            ImGui::CloseCurrentPopup(); confirmed = true; closed = true;
        }
        if (!s_inputDialogRunner.btn1.empty())
        {
            if (!enter) ImGui::SameLine();
            if (ImGui::Button(s_inputDialogRunner.btn1.c_str(), ImVec2(120, 0)))
            { ImGui::CloseCurrentPopup(); confirmed = false; closed = true; }
        }

        if (closed)
        {
            std::string value = confirmed ? s_inputDialogRunner.value : std::string();
            if (s_inputDialogRunner.callback) s_inputDialogRunner.callback(value, confirmed);
            s_inputDialogRunner.name = "";
        }
        ImGui::EndPopup();
    }
    return closed;
}

ImGuiComponentBase::FileDialogData ImGuiComponentBase::s_fileDialogRunner;
ImGuiComponentBase::ConfirmDialogData ImGuiComponentBase::s_confirmDialogRunner;
ImGuiComponentBase::InputDialogData ImGuiComponentBase::s_inputDialogRunner;

static std::vector<osg::ref_ptr<Window>>& getFloatingWindows()
{
    static std::vector<osg::ref_ptr<Window>> s_windows;
    return s_windows;
}

void ImGuiComponentBase::registerFloatingWindow(Window* w)
{
    if (w == NULL) return;
    std::vector<osg::ref_ptr<Window>>& list = getFloatingWindows();
    for (size_t i = 0; i < list.size(); ++i) { if (list[i].get() == w) return; }
    list.push_back(w);
}

void ImGuiComponentBase::showFloatingWindows(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    std::vector<osg::ref_ptr<Window>>& list = getFloatingWindows();
    for (size_t i = 0; i < list.size();)
    {
        Window* w = list[i].get();
        if (w == NULL || !w->isOpen) { list.erase(list.begin() + i); continue; }
        w->show(mgr, content); ++i;
    }
}

void Window::resize(const osg::Vec2& p, const osg::Vec2& s)
{ pos = p; size = s; sizeApplied = false; }

bool Window::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    if (!isOpen) return false;
    if (!sizeApplied)
    {
        if (absolutePosSize)
            ImGui::SetNextWindowPos(ImVec2(pos[0], pos[1]), 0);
        else
            ImGui::SetNextWindowPos(
                ImVec2(vp->WorkPos[0] + pos[0] * vp->WorkSize[0],
                    vp->WorkPos[1] + pos[1] * vp->WorkSize[1]), 0, ImVec2(pivot[0], pivot[1]));
        if (size.length2() > 0.0f)
        {
            if (absolutePosSize)
                ImGui::SetNextWindowSize(ImVec2(size[0], size[1]));
            else
                ImGui::SetNextWindowSize(ImVec2(size[0] * vp->WorkSize[0], size[1] * vp->WorkSize[1]));
        }
        sizeApplied = true;
    }

    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::SetNextWindowBgAlpha(alpha);
    ImGui::SetNextWindowCollapsed(collapsed);
    if (useMenuBar) flags |= ImGuiWindowFlags_MenuBar;
    style.WindowBorderSize = withBorder ? 1.0f : 0.0f;
    
    bool done = ImGui::Begin(name.c_str(), &isOpen, flags);
    if (done)
    {
        ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
        rectRT.set((p[0] - vp->WorkPos[0]) / vp->WorkSize[0], (p[1] - vp->WorkPos[1]) / vp->WorkSize[1],
                   s[0] / vp->WorkSize[0], s[1] / vp->WorkSize[1]);
    }
    return done;
}

void Window::showEnd()
{ ImGui::End(); }

bool Label::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    size_t attrSize = attributes.size();
    for (size_t i = 0; i < texts.size(); ++i)
    {
        const std::string& t = texts[i];
        if (i < attrSize)
        {
            TextData& td = attributes[i];
            bool colored = td.color.length2() > 0.0f;
            if (td.useBullet) ImGui::Bullet();

            if (colored)
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(td.color[0], td.color[1], td.color[2], 1.0f));
            if (td.wrapped) ImGui::TextWrapped("%s", t.c_str());
            else if (td.disabled) ImGui::TextDisabled("%s", t.c_str());
            else ImGui::Text("%s", t.c_str());
            if (colored) ImGui::PopStyleColor();
        }
        else
            ImGui::Text("%s", t.c_str());
    }
    return true;
}

bool Button::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = false;
    if (repeatable) ImGui::PushButtonRepeat(true);
    if (readonly) ImGui::BeginDisabled();
    if (styled)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, (ImVec4)styleNormal);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, (ImVec4)styleHovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, (ImVec4)styleActive);
        done = isSmall ? ImGui::SmallButton(name.c_str())
                       : ImGui::Button(name.c_str(), ImVec2(size[0], size[1]));
        ImGui::PopStyleColor(3);
    }
    else
        done = isSmall ? ImGui::SmallButton(name.c_str())
                       : ImGui::Button(name.c_str(), ImVec2(size[0], size[1]));
    if (readonly) ImGui::EndDisabled();
    
    if (repeatable) ImGui::PopButtonRepeat();
    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

bool ImageButton::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = false;
    ImTextureID img = content->ImGuiTextures[name];
    if (imageOnly)
        ImGui::Image(img, ImVec2(size[0], size[1]), ImVec2(uv0[0], uv0[1]), ImVec2(uv1[0], uv1[1]));
    else
        done = ImGui::ImageButton(name.c_str(), img, ImVec2(size[0], size[1]),
                                  ImVec2(uv0[0], uv0[1]), ImVec2(uv1[0], uv1[1]));

    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

bool ImageViewerWindow::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    if (!isOpen) return false;
    if (!Window::show(mgr, content)) { showEnd(); return false; }

    ImTextureID texture = (content && content->ImGuiTextures.find(imageName) != content->ImGuiTextures.end())
                        ? content->ImGuiTextures[imageName] : (ImTextureID)0;
    if (texture == (ImTextureID)0 || imageSize[0] <= 0.0f || imageSize[1] <= 0.0f)
    {
        ImGui::TextDisabled("%s", TR("(no image)").c_str());
        showEnd(); return true;
    }

    float reserved = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + 4.0f;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float canvasW = (avail.x > 1.0f) ? avail.x : 1.0f;
    float canvasH = (avail.y > reserved) ? (avail.y - reserved) : 1.0f;
    float fitScale = canvasW / imageSize[0];
    float scaleY = canvasH / imageSize[1];
    if (scaleY < fitScale) fitScale = scaleY;
    if (fitScale <= 0.01f) fitScale = 0.01f;
    if (fitToWindow) zoom = fitScale;
    if (zoom < 0.01f) zoom = 0.01f; else if (zoom > 32.0f) zoom = 32.0f;

    if (ImGui::Button("-##imagezoomout"))
    { fitToWindow = false; zoom = (zoom > 0.0125f) ? (zoom / 1.25f) : 0.01f; }
    ImGui::SameLine();
    float zoomPercent = zoom * 100.0f;
    ImGui::SetNextItemWidth(140.0f);
    if (ImGui::SliderFloat("##imagezoom", &zoomPercent, 1.0f, 1600.0f, "%.0f%%",
                           ImGuiSliderFlags_Logarithmic))
    { fitToWindow = false; zoom = zoomPercent / 100.0f; }
    ImGui::SameLine();
    if (ImGui::Button("+##imagezoomin"))
    { fitToWindow = false; zoom = (zoom < 25.6f) ? (zoom * 1.25f) : 32.0f; }
    ImGui::SameLine();
    if (ImGui::Button(TR("Fit").c_str())) { fitToWindow = true; }
    ImGui::SameLine();
    if (ImGui::Button(TR("1:1").c_str())) { fitToWindow = false; zoom = 1.0f; }
    if (replaceCallback)
    {
        ImGui::SameLine();
        if (ImGui::Button(TR("Replace...").c_str()))
            replaceCallback(mgr, content, this);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%d x %d", (int)imageSize[0], (int)imageSize[1]);
    ImGui::Separator();

    float dispW = imageSize[0] * zoom, dispH = imageSize[1] * zoom;
    ImGui::BeginChild("##imagecanvas", ImVec2(0.0f, 0.0f), true,
                      ImGuiWindowFlags_HorizontalScrollbar);
    {
        ImVec2 childSize = ImGui::GetContentRegionAvail();
        ImVec2 curPos = ImGui::GetCursorPos();
        if (dispW < childSize.x) curPos.x += (childSize.x - dispW) * 0.5f;
        if (dispH < childSize.y) curPos.y += (childSize.y - dispH) * 0.5f;
        ImGui::SetCursorPos(curPos);
        ImGui::Image(texture, ImVec2(dispW, dispH));
        if (ImGui::IsItemHovered())
        {
            float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0.0f)
            {
                fitToWindow = false;
                zoom *= (wheel > 0.0f) ? 1.15f : (1.0f / 1.15f);
                if (zoom < 0.01f) zoom = 0.01f; else if (zoom > 32.0f) zoom = 32.0f;
            }
        }
    }
    ImGui::EndChild();
    showEnd(); return true;
}

bool CheckBox::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = ImGui::Checkbox(name.c_str(), &value);
    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

bool ComboBox::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    std::vector<const char*> itemValues(items.size());
    for (size_t i = 0; i < items.size(); ++i) itemValues[i] = items[i].c_str();
    
    bool done = false;
    if (width > 0) ImGui::PushItemWidth((float)width);
    if (readonly) ImGui::BeginDisabled();
    if (itemValues.empty())
        done = ImGui::Combo(name.c_str(), &index, (const char**)NULL, 0);
    else
        done = ImGui::Combo(name.c_str(), &index, &itemValues[0], (int)items.size());
    if (readonly) ImGui::EndDisabled();
    if (width > 0) ImGui::PopItemWidth();

    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

bool RadioButtonGroup::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    int lastValue = value;
    for (size_t i = 0; i < buttons.size(); ++i)
    {
        RadioData& td = buttons[i];
        ImGui::RadioButton(td.name.c_str(), &value, i);
        if (inSameLine && i < buttons.size() - 1) ImGui::SameLine();
        if (!td.tooltip.empty()) showTooltip(td.tooltip);
    }

    if (lastValue != value && callback) callback(mgr, content, this);
    return lastValue != value;
}

bool InputField::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = false; size_t length = value.size() + 10;
    if (length > 128) length = 128; value.resize(length);
    if (width > 0) ImGui::PushItemWidth((float)width);
    if (readonly) ImGui::BeginDisabled();
    if (placeholder.empty())
        done = ImGui::InputTextEx(name.c_str(), NULL, &value[0], length,
                                  ImVec2(size[0], size[1]), flags, NULL, NULL);
    else
        done = ImGui::InputTextEx(name.c_str(), placeholder.c_str(), &value[0], length,
                                  ImVec2(size[0], size[1]), flags, NULL, NULL);
    if (readonly) ImGui::EndDisabled();
    if (width > 0) ImGui::PopItemWidth();

    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

static bool ImGUI_InputUInt(const char* label, unsigned int* v, int step,
                            int step_fast, ImGuiInputTextFlags flags)
{
    // Hexadecimal input provided as a convenience but the flag name is awkward.
    // Typically you'd use InputText() to parse your own data, if you want to handle prefixes.
    const char* format = (flags & ImGuiInputTextFlags_CharsHexadecimal) ? "%08X" : "%u";
    return ImGui::InputScalar(label, ImGuiDataType_U32, (void*)v, (void*)(step > 0 ? &step : NULL),
                              (void*)(step_fast > 0 ? &step_fast : NULL), format, flags);
}

bool InputValueField::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = false;
    if (width > 0) ImGui::PushItemWidth((float)width);
    if (readonly) ImGui::BeginDisabled();
    switch (type)
    {
    case IntValue:
        {
            int valueI = (int)value;
            done = ImGui::InputInt(name.c_str(), &valueI, (int)step, (int)step * 5, flags);
            if (done) value = (double)valueI;
            if (minValue < maxValue) value = osg::clampBetween((double)valueI, minValue, maxValue);
        }
        break;
    case UIntValue:
        {
            unsigned int valueI = (unsigned int)value;
            done = ImGUI_InputUInt(name.c_str(), &valueI, (int)step, (int)step * 5, flags);
            if (done) value = (double)valueI;
            if (minValue < maxValue) value = osg::clampBetween((double)valueI, minValue, maxValue);
        }
        break;
    case FloatValue:
        {
            float valueF = (float)value;
            if (format.empty()) format = "%.5f";
            done = ImGui::InputFloat(name.c_str(), &valueF, (float)step, (float)step * 5,
                                     format.c_str(), flags);
            if (done) value = (double)valueF;
            if (minValue < maxValue) value = osg::clampBetween((double)valueF, minValue, maxValue);
        }
        break;
    case DoubleValue:
        if (format.empty()) format = "%.5f";
        done = ImGui::InputDouble(name.c_str(), &value, step, step * 5, format.c_str(), flags);
        if (minValue < maxValue) value = osg::clampBetween(value, minValue, maxValue);
        break;
    }
    if (readonly) ImGui::EndDisabled();

    if (width > 0) ImGui::PopItemWidth();
    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

bool InputVectorField::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = false;
    if (readonly) ImGui::BeginDisabled();
    if (asColor)
    {
        float valueF[4] = { (float)vecValue[0], (float)vecValue[1],
                            (float)vecValue[2], (float)vecValue[3] };
        done = ImGui::ColorEdit4(name.c_str(), valueF, (ImGuiColorEditFlags)flags);
        vecValue.set((double)valueF[0], (double)valueF[1], (double)valueF[2], (double)valueF[3]);
        if (readonly) ImGui::EndDisabled();

        if (!tooltip.empty()) showTooltip(tooltip);
        if (done && callback) callback(mgr, content, this);
        return done;
    }

    switch (type)
    {
    case IntValue:
        {
            int valueI[4] = { (int)vecValue[0], (int)vecValue[1],
                              (int)vecValue[2], (int)vecValue[3] };
            done = ImGui::InputScalarN(name.c_str(), ImGuiDataType_S32, valueI, vecNumber,
                                       (step > 0 ? &step : NULL), NULL, "%d", flags);
            vecValue.set((double)valueI[0], (double)valueI[1], (double)valueI[2], (double)valueI[3]);
        }
        break;
    case UIntValue:
        {
            unsigned int valueI[4] = { (unsigned int)vecValue[0], (unsigned int)vecValue[1],
                                       (unsigned int)vecValue[2], (unsigned int)vecValue[3] };
            done = ImGui::InputScalarN(name.c_str(), ImGuiDataType_U32, valueI, vecNumber,
                                       (step > 0 ? &step : NULL), NULL, "%d", flags);
            vecValue.set((double)valueI[0], (double)valueI[1], (double)valueI[2], (double)valueI[3]);
        }
        break;
    case FloatValue:
        {
            float valueF[4] = { (float)vecValue[0], (float)vecValue[1],
                                (float)vecValue[2], (float)vecValue[3] };
            if (format.empty()) format = "%.5f";
            done = ImGui::InputScalarN(name.c_str(), ImGuiDataType_Float, valueF, vecNumber,
                                       (step > 0 ? &step : NULL), NULL, format.c_str(), flags);
            vecValue.set((double)valueF[0], (double)valueF[1], (double)valueF[2], (double)valueF[3]);
        }
        break;
    case DoubleValue:
        if (format.empty()) format = "%.5f";
        done = ImGui::InputScalarN(name.c_str(), ImGuiDataType_Double, vecValue.ptr(), vecNumber,
                                   (step > 0 ? &step : NULL), NULL, format.c_str(), flags);
        break;
    }
    if (readonly) ImGui::EndDisabled();

    if (minValue < maxValue) for (int n = 0; n < 4; ++n)
        vecValue[n] = osg::clampBetween(vecValue[n], minValue, maxValue);
    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

bool Slider::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool done = false;
    switch (type)
    {
    case IntValue:
        {
            int valueI = (int)value;
            if (format.empty()) format = "%d";
            if (shape == Knob)
                done = ImGuiKnobs::KnobInt(name.c_str(), &valueI, (int)minValue, (int)maxValue,
                                           0.0f, format.c_str(), 1, size[1], flags);
            else if (shape == Vertical)
                done = ImGui::VSliderInt(name.c_str(), ImVec2(size[0], size[1]), &valueI,
                                         (int)minValue, (int)maxValue, format.c_str(), flags);
            else
                done = ImGui::SliderInt(name.c_str(), &valueI, (int)minValue, (int)maxValue,
                                        format.c_str(), flags);
            value = (double)valueI;
        }
        break;
    case FloatValue:
        {
            float valueF = (float)value;
            if (format.empty()) format = "%.3f";
            if (shape == Knob)
                done = ImGuiKnobs::Knob(name.c_str(), &valueF, (float)minValue, (float)maxValue,
                                        0.0f, format.c_str(), 1, size[1], flags);
            else if (shape == Vertical)
                done = ImGui::VSliderFloat(name.c_str(), ImVec2(size[0], size[1]), &valueF,
                                          (float)minValue, (float)maxValue, format.c_str(), flags);
            else
                done = ImGui::SliderFloat(name.c_str(), &valueF, (float)minValue, (float)maxValue,
                                          format.c_str(), flags);
            value = (double)valueF;
        }
        break;
    }

    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

bool MenuBarBase::findItemByName(const std::string& name, const MenuItemData& parent, MenuItemData& item)
{
    for (size_t j = 0; j < parent.subItems.size(); ++j)
    { if (findItemByName(name, parent.subItems[j], item)) return true; }

    size_t indexSharp = parent.name.find("##");
    if (parent.name == name) { item = parent; return true; }
    else if (parent.name.substr(0, indexSharp) == name) { item = parent; return true; }
    else return false;
}

bool MenuBarBase::findItemByName(const std::string& name, MenuData& parent, MenuItemData& item)
{
    for (size_t i = 0; i < menuDataList.size(); ++i)
    {
        MenuData& md = menuDataList[i];
        for (size_t j = 0; j < md.items.size(); ++j)
        {
            if (findItemByName(name, md.items[j], item))
            { parent = md; return true; }
        }
    }
    return false;
}

ImGuiComponentBase::ActionCallback MenuBarBase::getItemCallback(const std::string& name)
{
    MenuData md(""); MenuItemData mid("");
    if (findItemByName(name, md, mid)) return mid.callback; else return ActionCallback();
}

void MenuBarBase::showMenuItem(MenuItemData& mid, ImGuiManager* mgr, ImGuiContentHandler* content)
{
    if (mid.name.empty()) ImGui::Separator();
    else if (mid.subItems.empty())
    {
        bool selected = mid.selected;
        ImGui::MenuItem(
            mid.name.c_str(), (mid.shortcut.empty() ? NULL : mid.shortcut.c_str()),
            &mid.selected, mid.enabled);
        if (!mid.tooltip.empty()) showTooltip(mid.tooltip);

        if (selected != mid.selected)
        {
            if (mid.callback) (mid.callback)(mgr, content, this);
            if (!mid.checkable) mid.selected = false;
        }
    }
    else if (ImGui::BeginMenu(mid.name.c_str(), mid.enabled))
    {
        for (size_t j = 0; j < mid.subItems.size(); ++j)
        {
            MenuItemData& subMid = mid.subItems[j];
            showMenuItem(subMid, mgr, content);
        }
        ImGui::EndMenu();
    }
}

void MenuBarBase::showMenu(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    for (size_t i = 0; i < menuDataList.size(); ++i)
    {
        MenuData& md = menuDataList[i];
        if (ImGui::BeginMenu(md.name.c_str(), md.enabled))
        {
            for (size_t j = 0; j < md.items.size(); ++j)
            {
                MenuItemData& mid = md.items[j];
                showMenuItem(mid, mgr, content);
            }
            ImGui::EndMenu();
        }
    }
}

bool MenuBar::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool began = ImGui::BeginMenuBar();  // parent window must have ImGuiWindowFlags_MenuBar flag
    if (began) { showMenu(mgr, content); ImGui::EndMenuBar(); } return began;
}

MenuBar::MenuItemData MenuBar::MenuItemData::separator("");

bool MainMenuBar::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    bool began = ImGui::BeginMainMenuBar();
    if (began) { showMenu(mgr, content); ImGui::EndMainMenuBar(); } return began;
}

bool ListView::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    std::vector<const char*> itemValues(items.size());
    for (size_t i = 0; i < items.size(); ++i) itemValues[i] = items[i]->name.c_str();

    bool done = false;
    if (itemValues.empty())
        done = ImGui::ListBox(name.c_str(), &index, NULL, 0, rows);
    else
        done = ImGui::ListBox(name.c_str(), &index, &itemValues[0], (int)items.size(), rows);

    if (!tooltip.empty()) showTooltip(tooltip);
    if (done && callback) callback(mgr, content, this);
    return done;
}

/// TreeView related

static void findTreeParentRecursively(TreeView::TreeData* td, std::vector<TreeView::TreeData*>& output,
                                      TreeView::TreeData* child)
{
    if (td == child) return;
    for (size_t i = 0; i < td->children.size(); ++i)
    {
        TreeView::TreeData* item = td->children[i].get();
        if (item == child) output.push_back(td);
        findTreeParentRecursively(item, output, child);
    }
}

static void findTreeDataRecursively(TreeView::TreeData& td, std::vector<TreeView::TreeData*>& output,
                                    const std::string& id, const std::string& name, osg::Referenced* ud)
{
    if (!id.empty()) { if (id == td.id) {output.push_back(&td); return;} }
    else if (!name.empty()) { if (name == td.name) output.push_back(&td); }
    else if (ud) { if (ud == td.userData) output.push_back(&td); }
    for (size_t i = 0; i < td.children.size(); ++i)
        findTreeDataRecursively(*td.children[i], output, id, name, ud);
}

std::vector<TreeView::TreeData*> TreeView::findParents(TreeView::TreeData* child) const
{
    std::vector<TreeView::TreeData*> output;
    for (size_t i = 0; i < treeDataList.size(); ++i)
        findTreeParentRecursively(treeDataList[i], output, child);
    return output;
}

std::vector<TreeView::TreeData*> TreeView::findByName(const std::string& name) const
{
    std::vector<TreeView::TreeData*> output;
    for (size_t i = 0; i < treeDataList.size(); ++i)
        findTreeDataRecursively(*treeDataList[i], output, "", name, NULL);
    return output;
}

std::vector<TreeView::TreeData*> TreeView::findByUserData(osg::Referenced* ud) const
{
    std::vector<TreeView::TreeData*> output;
    for (size_t i = 0; i < treeDataList.size(); ++i)
        findTreeDataRecursively(*treeDataList[i], output, "", "", ud);
    return output;
}

TreeView::TreeData* TreeView::findByID(const std::string& id) const
{
    std::vector<TreeView::TreeData*> output;
    for (size_t i = 0; i < treeDataList.size(); ++i)
        findTreeDataRecursively(*treeDataList[i], output, id, "", NULL);
    return output.empty() ? NULL : output[0];
}

void TreeView::showItemInView(const std::string& id)
{
    pendingScrollItemID = id; pendingOpenItemIDs.clear();
    TreeData* target = findByID(id);
    if (target == NULL) { pendingScrollItemID.clear(); return; }

    // Remember all ancestors: they have to be opened while drawing, otherwise the item row would not
    // be generated at all and could not be scrolled to
    std::vector<TreeData*> parents = findParents(target);
    for (size_t i = 0; i < parents.size(); ++i) pendingOpenItemIDs.push_back(parents[i]->id);
}

bool TreeView::show(ImGuiManager* mgr, ImGuiContentHandler* content)
{
    for (size_t i = 0; i < treeDataList.size(); ++i)
    {
        TreeData& td = *treeDataList[i];
        showRecursively(td, mgr, content);
    }
    pendingOpenItemIDs.clear();
    return !selectedItemID.empty();
}

void TreeView::showRecursively(TreeData& td, ImGuiManager* mgr, ImGuiContentHandler* content)
{
    if (td.id.empty()) td.id = td.name;
    if (!selectedItemID.empty() && selectedItemID != td.id)
        td.flags &= ~ImGuiTreeNodeFlags_Selected;
    if (td.children.empty()) td.flags |= ImGuiTreeNodeFlags_Leaf;
    else td.flags &= ~ImGuiTreeNodeFlags_Leaf;

    ImGui::PushStyleColor(ImGuiCol_Text, td.color);
    if (td.showVisCheck)
    {
        bool vis = td.visState;
        ImGui::PushID(td.id.c_str());
        if (ImGui::Checkbox("##vis", &vis) && callbackCB)
        {
            td.visState = vis;
            callbackCB(mgr, content, this, td.id, vis);
        }
        ImGui::PopID();
        ImGui::SameLine();
    }

    // Open ancestors of a pending "show in view" item so that its row is generated
    // during this frame (must precede the tree node itself, not the checkbox above)
    for (size_t i = 0; i < pendingOpenItemIDs.size(); ++i)
    {
        if (pendingOpenItemIDs[i] == td.id) { ImGui::SetNextItemOpen(true); break; }
    }
    bool opened = ImGui::TreeNodeEx(td.name.c_str(), td.flags);

    // Scroll right after drawing the target row (before its children change ImGui's last item)
    if (!pendingScrollItemID.empty() && pendingScrollItemID == td.id)
    {
        ImGui::SetScrollHereY(0.5f); pendingScrollItemID.clear();
    }

    if (opened)
    {
        if (ImGui::IsItemClicked(0))
        {
            td.flags |= ImGuiTreeNodeFlags_Selected; selectedItemID = td.id;
            if (callback) callback(mgr, content, this, td.id);
        }
        else if (ImGui::IsItemClicked(1))
        {
            td.flags |= ImGuiTreeNodeFlags_Selected; selectedItemID = td.id;
            if (callback) callback(mgr, content, this, td.id);
            if (callbackR) callbackR(mgr, content, this, td.id);
        }

        if (!td.state.empty())
        {
            ImGui::SameLine(); if (ImGui::SmallButton(td.state.c_str()))
            { if (callbackSB) callbackSB(mgr, content, this, td.id); }
        }

        if (!td.tooltip.empty()) showTooltip(td.tooltip);
        for (size_t i = 0; i < td.children.size(); ++i)
            showRecursively(*td.children[i], mgr, content);
        ImGui::TreePop();
    }
    ImGui::PopStyleColor();
}
