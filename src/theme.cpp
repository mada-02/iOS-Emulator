#include "theme.h"

#include "skin.h"

#include "imgui_internal.h"   // ShadeVertsLinearColorGradientKeepAlpha, FindRenderedTextEnd
#include "imgui_stdlib.h"

#include <algorithm>
#include <cmath>

ImFont *g_boldFont = nullptr, *g_lightFont = nullptr;
bool g_icons = false, g_moving = false;

static bool g_onDark = false;   // inside an alert, whose text is white

// ---- Fonts and style -------------------------------------------------------------------------

namespace {

float Em() { return ImGui::GetFontSize(); }

// Maps a font file into memory. The fonts for all of the world's writing are tens of megabytes, and
// this way only the pages with glyphs in use are ever read. ImGui needs them until the app ends.
bool MapFile(const fs::path &file, void *&data, int &size) {
    HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    size = int(GetFileSize(handle, nullptr));
    HANDLE mapping = CreateFileMappingW(handle, nullptr, PAGE_READONLY, 0, 0, nullptr);
    data = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;
    if (mapping)
        CloseHandle(mapping);   // the view keeps the file open
    CloseHandle(handle);
    return data != nullptr;
}

// One ImGui font out of several files: a glyph comes from the first that has it, when it's first
// shown, so names and paths in any language work. Files Windows lacks are skipped.
ImFont *LoadFont(const std::vector<const wchar_t *> &files, float size) {
    wchar_t windows[MAX_PATH] = L"C:\\Windows";
    GetWindowsDirectoryW(windows, MAX_PATH);
    ImFont *font = nullptr;
    for (const wchar_t *name : files) {
        ImFontConfig config;
        config.MergeMode = font != nullptr;
        config.FontDataOwnedByAtlas = false;
        const bool icons = std::wstring(name) == L"segmdl2.ttf";
        if (icons)
            config.GlyphOffset = ImVec2(0, std::floor(size * 0.17f));   // they sit high next to the letters
        void *data = nullptr;
        int bytes = 0;
        if (!MapFile(fs::path(windows) / "Fonts" / name, data, bytes))
            continue;
        ImFont *added = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, bytes, size, &config);
        g_icons |= icons && added;
        if (!font)
            font = added;
    }
    return font;
}

// `color` faded by the style's alpha, as ImGui fades disabled widgets.
ImU32 Fade(ImU32 color) { return ImGui::GetColorU32(color); }

float Alpha() { return ImGui::GetStyle().Alpha; }

}  // namespace

void SetupTheme(float scale) {
    // Arial is the nearest Windows has to the Helvetica of old iOS. The rest fill in what it lacks:
    // icons, symbols, Chinese and Japanese, Korean, Thai, and the scripts of India.
    const float size = std::floor(17 * scale);
    const std::vector<const wchar_t *> others = {L"segmdl2.ttf", L"segoeui.ttf", L"seguisym.ttf", L"msyh.ttc",
                                                 L"malgun.ttf",  L"leelawui.ttf", L"Nirmala.ttc", L"Nirmala.ttf"};
    auto family = [&](std::vector<const wchar_t *> files) {
        files.insert(files.end(), others.begin(), others.end());
        return LoadFont(files, size);
    };
    ImFont *regular = family({L"arial.ttf"});
    g_boldFont = family({L"arialbd.ttf", L"msyhbd.ttc", L"malgunbd.ttf"});
    g_lightFont = family({L"segoeuil.ttf"});
    if (!regular)
        regular = ImGui::GetIO().Fonts->AddFontDefault();
    for (ImFont **font : {&g_boldFont, &g_lightFont})
        if (!*font)
            *font = regular;

    ImGui::StyleColorsLight();
    ImGuiStyle &style = ImGui::GetStyle();
    style.FontSizeBase = size;
    style.WindowRounding = 0;
    style.WindowBorderSize = 0;
    style.ChildRounding = 10;
    style.FrameRounding = 6;
    style.FrameBorderSize = 1;
    style.PopupRounding = 8;
    style.GrabRounding = 6;
    style.ScrollbarSize = 12;
    style.ScrollbarRounding = 6;
    style.TabRounding = 5;
    style.FramePadding = ImVec2(10, 6);
    style.ItemSpacing = ImVec2(8, 8);
    style.WindowPadding = ImVec2(16, 14);
    ImVec4 *colors = style.Colors;
    colors[ImGuiCol_Text] = kInk;
    colors[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.58f, 0.64f, 1);
    colors[ImGuiCol_WindowBg] = ImVec4(0.78f, 0.81f, 0.84f, 1);
    colors[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    colors[ImGuiCol_PopupBg] = ImVec4(0.97f, 0.975f, 0.98f, 1);
    colors[ImGuiCol_Border] = ImVec4(0.62f, 0.65f, 0.70f, 1);
    colors[ImGuiCol_FrameBg] = ImVec4(1, 1, 1, 1);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.95f, 0.97f, 1.00f, 1);
    colors[ImGuiCol_FrameBgActive] = ImVec4(1, 1, 1, 1);
    colors[ImGuiCol_MenuBarBg] = ImVec4(0.93f, 0.925f, 0.91f, 1);
    colors[ImGuiCol_Header] = ImVec4(0.36f, 0.67f, 0.95f, 0.35f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.36f, 0.67f, 0.95f, 0.40f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.36f, 0.67f, 0.95f, 0.60f);
    colors[ImGuiCol_CheckMark] = kGood;
    colors[ImGuiCol_SliderGrab] = ImVec4(0.45f, 0.70f, 0.20f, 1);
    colors[ImGuiCol_SliderGrabActive] = kGood;
    colors[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0.04f);
    colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.35f, 0.39f, 0.45f, 0.45f);
    colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.35f, 0.39f, 0.45f, 0.65f);
    colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.35f, 0.39f, 0.45f, 0.85f);
    colors[ImGuiCol_Tab] = ImVec4(0.84f, 0.86f, 0.89f, 1);
    colors[ImGuiCol_TabHovered] = ImVec4(0.75f, 0.86f, 0.97f, 1);
    colors[ImGuiCol_TabSelected] = ImVec4(0.55f, 0.76f, 0.96f, 1);
    colors[ImGuiCol_TabSelectedOverline] = kAccent;
    colors[ImGuiCol_TableHeaderBg] = ImVec4(0.87f, 0.89f, 0.92f, 1);
    colors[ImGuiCol_TableBorderLight] = ImVec4(0.83f, 0.85f, 0.88f, 1);
    colors[ImGuiCol_TableBorderStrong] = ImVec4(0.74f, 0.77f, 0.81f, 1);
    colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.93f, 0.955f, 0.985f, 1);
    colors[ImGuiCol_Separator] = ImVec4(0.80f, 0.82f, 0.85f, 1);
    colors[ImGuiCol_PlotHistogram] = ImVec4(0.45f, 0.70f, 0.20f, 1);
    colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.38f);
    colors[ImGuiCol_TextSelectedBg] = ImVec4(0.55f, 0.76f, 0.96f, 0.6f);
    style.ScaleAllSizes(scale);
}

// ---- Drawing ---------------------------------------------------------------------------------

ImVec2 TextSize(ImFont *font, float size, const std::string &text) {
    return (font ? font : ImGui::GetFont())->CalcTextSizeA(size, FLT_MAX, 0, text.c_str(), text.c_str() + text.size());
}

void PutText(ImDrawList *draw, ImFont *font, float size, ImVec2 at, ImU32 color, const std::string &text, ImU32 emboss, bool up) {
    if (!font)
        font = ImGui::GetFont();
    at = ImVec2(std::floor(at.x), std::floor(at.y));
    if (emboss)
        draw->AddText(font, size, ImVec2(at.x, at.y + (up ? -1 : 1)), Fade(emboss), text.c_str(), text.c_str() + text.size());
    draw->AddText(font, size, at, Fade(color), text.c_str(), text.c_str() + text.size());
}

void GradientRect(ImDrawList *draw, ImVec2 min, ImVec2 max, ImU32 top, ImU32 bottom, float rounding, ImDrawFlags corners, float alpha) {
    const int first = draw->VtxBuffer.Size;
    draw->AddRectFilled(min, max, IM_COL32(255, 255, 255, int(255 * alpha * Alpha())), rounding, corners);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, first, draw->VtxBuffer.Size, min, ImVec2(min.x, max.y), top, bottom);
}

void Pinstripes(ImDrawList *draw, ImVec2 min, ImVec2 max) {
    const float unit = std::max(1.0f, std::floor(Em() / 17));   // one pixel at 100% scaling
    draw->AddRectFilled(min, max, IM_COL32(197, 204, 212, 255));
    for (float x = min.x; x < max.x; x += 7 * unit)
        draw->AddRectFilled(ImVec2(x, min.y), ImVec2(std::min(x + 5 * unit, max.x), max.y), IM_COL32(203, 210, 217, 255));
}

namespace {

// iOS's gloss: a lighter upper half, a hard edge, and a lower half that brightens downwards.
struct Gloss {
    ImU32 top, middle, low, bottom, border;
};

void GlossRect(ImDrawList *draw, ImVec2 min, ImVec2 max, float rounding, const Gloss &gloss, ImDrawFlags corners = ImDrawFlags_RoundCornersAll) {
    const float half = std::floor((min.y + max.y) / 2);
    const auto both = [&](ImDrawFlags mask) { const ImDrawFlags c = corners & mask; return c ? c : ImDrawFlags_RoundCornersNone; };
    GradientRect(draw, min, ImVec2(max.x, half), gloss.top, gloss.middle, rounding, both(ImDrawFlags_RoundCornersTop));
    GradientRect(draw, ImVec2(min.x, half), max, gloss.low, gloss.bottom, rounding, both(ImDrawFlags_RoundCornersBottom));
    draw->AddRect(min, max, Fade(gloss.border), rounding, 1.0f, corners);
}

ImU32 Mix(ImU32 a, ImU32 b, float t) { return ImGui::ColorConvertFloat4ToU32(ImLerp(ImGui::ColorConvertU32ToFloat4(a), ImGui::ColorConvertU32ToFloat4(b), t)); }

// A button's gloss, brighter under the mouse and darker while pressed.
Gloss GlossOf(Look look, bool hovered, bool pressed) {
    Gloss g;
    switch (look) {
    case Look::Primary: g = {IM_COL32(197, 234, 126, 255), IM_COL32(146, 204, 70, 255), IM_COL32(106, 171, 28, 255), IM_COL32(134, 196, 58, 255), IM_COL32(74, 124, 16, 255)}; break;
    case Look::Danger: g = {IM_COL32(246, 156, 148, 255), IM_COL32(224, 88, 78, 255), IM_COL32(200, 38, 28, 255), IM_COL32(220, 74, 62, 255), IM_COL32(130, 20, 14, 255)}; break;
    case Look::Blue: g = {IM_COL32(150, 190, 240, 255), IM_COL32(86, 143, 220, 255), IM_COL32(48, 112, 204, 255), IM_COL32(86, 150, 228, 255), IM_COL32(28, 70, 140, 255)}; break;
    case Look::Glass: g = {IM_COL32(150, 164, 196, 255), IM_COL32(96, 114, 156, 255), IM_COL32(62, 82, 130, 255), IM_COL32(80, 100, 148, 255), IM_COL32(16, 26, 56, 255)}; break;
    default: g = {IM_COL32(255, 255, 255, 255), IM_COL32(240, 242, 245, 255), IM_COL32(225, 229, 234, 255), IM_COL32(238, 240, 243, 255), IM_COL32(138, 146, 158, 255)}; break;
    }
    if (hovered || pressed)
        for (ImU32 *color : {&g.top, &g.middle, &g.low, &g.bottom})
            *color = pressed ? Mix(*color, IM_COL32(0, 0, 0, 255), 0.2f)
                             : Mix(*color, look == Look::Plain ? IM_COL32(190, 216, 246, 255) : IM_COL32_WHITE, look == Look::Plain ? 0.45f : 0.16f);
    return g;
}

// The ink of a button's label, and the shadow that presses it into the button.
void LabelColors(Look look, ImU32 &ink, ImU32 &emboss) {
    ink = look == Look::Plain ? IM_COL32(43, 50, 62, 255) : IM_COL32_WHITE;
    emboss = look == Look::Plain ? IM_COL32(255, 255, 255, 230) : IM_COL32(0, 0, 0, 110);
}

std::string Shown(const char *label) { return std::string(label, ImGui::FindRenderedTextEnd(label)); }

// ImGui's own button does the work (its size, baseline and id), drawn invisible under ours.
bool GlossButton(const char *label, ImVec2 size, Look look, float fontScale = 1) {
    const std::string text = Shown(label);
    ImFont *font = look == Look::Plain ? ImGui::GetFont() : g_boldFont;
    const float fontSize = Em() * fontScale;
    const ImVec2 textSize = TextSize(font, fontSize, text), padding = ImGui::GetStyle().FramePadding;
    if (size.x == 0)
        size.x = textSize.x + padding.x * 2;
    for (ImGuiCol color : {ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive, ImGuiCol_Text})
        ImGui::PushStyleColor(color, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    if (!ImGui::IsItemVisible())
        return clicked;

    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const float rounding = std::min(ImGui::GetStyle().FrameRounding, (max.y - min.y) / 2);
    GlossRect(draw, min, max, rounding, GlossOf(look, ImGui::IsItemHovered(), ImGui::IsItemActive()));
    ImU32 ink, emboss;
    LabelColors(look, ink, emboss);
    PutText(draw, font, fontSize, ImVec2((min.x + max.x - textSize.x) / 2, (min.y + max.y - textSize.y) / 2), ink, text, emboss, look != Look::Plain);
    return clicked;
}

}  // namespace

// ---- Text ------------------------------------------------------------------------------------

void DimText(const std::string &text) {
    ImGui::TextColored(g_onDark ? ImVec4(0.78f, 0.83f, 0.93f, 1) : kDim, "%s", text.c_str());
}

void WrappedText(const std::string &text, ImVec4 color) {
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

void Heading(const std::string &text) {
    const ImVec2 at = ImGui::GetCursorScreenPos(), size = TextSize(g_boldFont, Em(), text);
    PutText(ImGui::GetWindowDrawList(), g_boldFont, Em(), ImVec2(at.x + Em() * 0.6f, at.y + Em() * 0.3f), IM_COL32(76, 86, 108, 255), text,
            IM_COL32(255, 255, 255, 200));
    ImGui::Dummy(ImVec2(size.x + Em(), Em() * 1.35f));
}

void Footer(const std::string &text) {
    ImGui::Indent(Em() * 0.6f);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.88f);
    WrappedText(text, ImVec4(0.30f, 0.34f, 0.42f, 1));
    ImGui::PopFont();
    ImGui::Unindent(Em() * 0.6f);
    ImGui::Spacing();
}

void Tooltip(const std::string &text) {
    if (text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        return;
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(1.0f, 1.0f, 0.88f, 1));   // the yellow of old Windows tips
    ImGui::PushStyleColor(ImGuiCol_Text, kInk);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 3);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
    if (ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(Em() * 24);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void CenterRow(float width) {
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > width)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - width) / 2);
}

// ---- Buttons ---------------------------------------------------------------------------------

bool Button(const char *label, ImVec2 size, Look look) { return GlossButton(label, size, look); }

bool Button(const char *label, bool enabled) {
    ImGui::BeginDisabled(!enabled);
    const bool clicked = GlossButton(label, ImVec2(0, 0), Look::Plain);
    ImGui::EndDisabled();
    return clicked;
}

bool SmallButton(const char *label) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x * 0.8f, 1));
    const bool clicked = GlossButton(label, ImVec2(0, 0), Look::Plain, 0.9f);
    ImGui::PopStyleVar();
    return clicked;
}

float ButtonWidth(const char *label) { return TextSize(nullptr, Em(), Shown(label)).x + ImGui::GetStyle().FramePadding.x * 2; }

bool IconButton(const char *glyph, const char *name, const std::string &tip, bool on) {
    ImGui::PushID(name);
    const Look look = on ? Look::Blue : Look::Plain;
    const bool clicked = g_icons ? GlossButton(glyph, ImVec2(ImGui::GetFrameHeight() * 1.4f, 0), look) : GlossButton(name, ImVec2(0, 0), look);
    ImGui::PopID();
    Tooltip(tip);
    return clicked;
}

bool Segmented(const char *id, const std::vector<std::string> &names, int &chosen, const std::vector<std::string> &tips) {
    const float height = ImGui::GetFrameHeight();
    float width = 0;   // every segment is as wide as the widest needs
    for (const auto &name : names)
        width = std::max(width, TextSize(g_boldFont, Em(), name).x + Em() * 1.6f);
    width = std::floor(width);
    ImDrawList *draw = ImGui::GetWindowDrawList();
    bool changed = false;
    ImGui::PushID(id);
    ImGui::BeginGroup();
    for (int i = 0; i < int(names.size()); i++) {
        if (i > 0)
            ImGui::SameLine(0, 0);
        if (ImGui::InvisibleButton(names[i].c_str(), ImVec2(width, height)) && chosen != i) {
            chosen = i;
            changed = true;
        }
        const Look look = chosen == i ? Look::Blue : Look::Plain;
        const ImDrawFlags corners = (i == 0 ? ImDrawFlags_RoundCornersLeft : 0) | (i + 1 == int(names.size()) ? ImDrawFlags_RoundCornersRight : 0);
        const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        GlossRect(draw, min, max, ImGui::GetStyle().FrameRounding, GlossOf(look, ImGui::IsItemHovered() && chosen != i, ImGui::IsItemActive()),
                  corners ? corners : ImDrawFlags_RoundCornersNone);
        ImU32 ink, emboss;
        LabelColors(look, ink, emboss);
        const ImVec2 size = TextSize(g_boldFont, Em(), names[i]);
        PutText(draw, g_boldFont, Em(), ImVec2((min.x + max.x - size.x) / 2, (min.y + max.y - size.y) / 2), ink, names[i], emboss, look != Look::Plain);
        if (i < int(tips.size()))
            Tooltip(tips[i]);
    }
    ImGui::EndGroup();
    ImGui::PopID();
    return changed;
}

// ---- Bars ------------------------------------------------------------------------------------

void EndBar(ImVec2 start, float width, float height) {
    ImGui::SetCursorScreenPos(start);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Dummy(ImVec2(width, height));
    ImGui::PopStyleVar();
}

// The bar being filled: one at a time.
static struct Bar {
    ImVec2 start;
    float width = 0, height = 0, x = 0, item = 0;
} g_bar;

bool NavBar(const std::string &title, const std::string &detail, const std::string &back) {
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, height = std::floor(Em() * 2.5f), middle = start.y + height / 2;
    const ImVec2 end(start.x + width, start.y + height);
    const float half = std::floor(middle);
    GradientRect(draw, start, ImVec2(end.x, half), IM_COL32(176, 188, 205, 255), IM_COL32(136, 155, 179, 255));
    GradientRect(draw, ImVec2(start.x, half), end, IM_COL32(129, 149, 175, 255), IM_COL32(109, 132, 162, 255));
    draw->AddLine(start, ImVec2(end.x, start.y), IM_COL32(205, 213, 223, 255));
    draw->AddLine(ImVec2(start.x, end.y - 1), ImVec2(end.x, end.y - 1), IM_COL32(45, 54, 66, 255));

    const ImU32 shadow = IM_COL32(0, 0, 0, 120);
    float left = start.x + Em() * 0.6f, right = end.x - Em() * 0.8f;
    bool clicked = false;
    if (!back.empty()) {   // a button that points left
        const float size = Em() * 0.88f, tall = std::floor(height * 0.68f), tip = std::floor(tall * 0.42f);
        const ImVec2 text = TextSize(g_boldFont, size, back), min(left, std::floor(middle - tall / 2)), max(min.x + tip + text.x + Em() * 1.0f, min.y + tall);
        ImGui::SetCursorScreenPos(min);
        clicked = ImGui::InvisibleButton("back", ImVec2(max.x - min.x, tall));
        const bool lit = ImGui::IsItemHovered(), pressed = ImGui::IsItemActive();
        auto shape = [&] {
            draw->PathLineTo(ImVec2(min.x + tip, max.y));
            draw->PathLineTo(ImVec2(min.x, middle));
            draw->PathLineTo(ImVec2(min.x + tip, min.y));
            draw->PathArcToFast(ImVec2(max.x - 5, min.y + 5), 5, 9, 12);
            draw->PathArcToFast(ImVec2(max.x - 5, max.y - 5), 5, 0, 3);
        };
        const int first = draw->VtxBuffer.Size;
        shape();
        draw->PathFillConvex(IM_COL32_WHITE);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(draw, first, draw->VtxBuffer.Size, min, ImVec2(min.x, max.y),
                                                      pressed ? IM_COL32(48, 70, 104, 255) : lit ? IM_COL32(140, 164, 200, 255) : IM_COL32(120, 144, 182, 255),
                                                      pressed ? IM_COL32(40, 60, 92, 255) : lit ? IM_COL32(84, 112, 156, 255) : IM_COL32(70, 98, 142, 255));
        shape();
        draw->PathStroke(IM_COL32(42, 58, 84, 255), 1.0f, ImDrawFlags_Closed);
        PutText(draw, g_boldFont, size, ImVec2(min.x + tip + Em() * 0.3f, middle - text.y / 2), IM_COL32_WHITE, back, shadow, true);
        left = max.x + Em() * 0.6f;
    }
    if (!detail.empty()) {
        const ImVec2 size = TextSize(nullptr, Em() * 0.92f, detail);
        right -= size.x;
        PutText(draw, nullptr, Em() * 0.92f, ImVec2(right, middle - size.y / 2), IM_COL32(238, 242, 248, 255), detail, shadow, true);
        right -= Em();
    }
    // Centred in the window, as on iOS, unless what's at the ends leaves no room for that.
    const float size = Em() * 1.18f;
    const ImVec2 text = TextSize(g_boldFont, size, title);
    const float x = std::max(left, std::min(start.x + (width - text.x) / 2, right - text.x));
    draw->PushClipRect(ImVec2(left, start.y), ImVec2(std::max(left, right), end.y), true);
    PutText(draw, g_boldFont, size, ImVec2(x, middle - text.y / 2), IM_COL32_WHITE, title, shadow, true);
    draw->PopClipRect();
    EndBar(start, width, height);
    return clicked;
}

void BeginToolbar() {
    g_bar = {ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail().x, std::floor(Em() * 4.1f)};
    g_bar.x = g_bar.start.x + Em() * 0.4f;
    const ImVec2 end(g_bar.start.x + g_bar.width, g_bar.start.y + g_bar.height);
    GradientRect(ImGui::GetWindowDrawList(), g_bar.start, end, IM_COL32(255, 255, 255, 255), IM_COL32(232, 234, 238, 255));
}

bool ToolbarButton(const char *picture, const char *name, const std::string &tip, bool enabled) {
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float textSize = Em() * 0.9f, art = std::floor(Em() * 2.1f);
    const ImVec2 text = TextSize(nullptr, textSize, name);
    const ImVec2 min(g_bar.x, g_bar.start.y + 3), max(min.x + std::max(text.x + Em() * 1.0f, Em() * 4), g_bar.start.y + g_bar.height - 4);
    ImGui::SetCursorScreenPos(min);
    ImGui::BeginDisabled(!enabled);
    const bool clicked = ImGui::InvisibleButton(name, ImVec2(max.x - min.x, max.y - min.y));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
        GradientRect(draw, min, max, IM_COL32(238, 247, 255, 255), ImGui::IsItemActive() ? IM_COL32(150, 200, 245, 255) : IM_COL32(196, 225, 250, 255), 5);
        draw->AddRect(min, max, IM_COL32(120, 176, 228, 255), 5);
    }
    const float middle = std::floor((min.x + max.x) / 2);
    const unsigned texture = SvgTexture(std::string("icons\\") + picture, int(art));
    const ImVec2 at(std::floor(middle - art / 2), min.y + Em() * 0.12f);
    if (texture)
        draw->AddImage(ImTextureID(texture), at, ImVec2(at.x + art, at.y + art), ImVec2(0, 0), ImVec2(1, 1), Fade(IM_COL32_WHITE));
    PutText(draw, nullptr, textSize, ImVec2(middle - text.x / 2, max.y - text.y - Em() * 0.1f), IM_COL32(30, 34, 42, 255), name);
    ImGui::EndDisabled();
    Tooltip(tip);
    g_bar.x = max.x + Em() * 0.15f;
    return clicked;
}

void ToolbarSeparator() {
    const float x = std::floor(g_bar.x + Em() * 0.35f);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x, g_bar.start.y + Em() * 0.6f), ImVec2(x, g_bar.start.y + g_bar.height - Em() * 0.6f), IM_COL32(196, 200, 207, 255));
    g_bar.x = x + Em() * 0.4f;
}

void EndToolbar() { EndBar(g_bar.start, g_bar.width, g_bar.height); }

float BottomBarHeight() { return std::floor(Em() * 3.0f); }

void BeginBottomBar(int count) {
    g_bar = {ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail().x, BottomBarHeight()};
    g_bar.item = std::floor(std::min(g_bar.width / count, Em() * 5.2f));
    g_bar.x = std::floor(g_bar.start.x + (g_bar.width - g_bar.item * count) / 2);
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 end(g_bar.start.x + g_bar.width, g_bar.start.y + g_bar.height);
    const float half = std::floor((g_bar.start.y + end.y) / 2);
    GradientRect(draw, g_bar.start, ImVec2(end.x, half), IM_COL32(66, 66, 68, 255), IM_COL32(28, 28, 30, 255));
    draw->AddRectFilled(ImVec2(g_bar.start.x, half), end, IM_COL32(0, 0, 0, 255));
    draw->AddLine(g_bar.start, ImVec2(end.x, g_bar.start.y), IM_COL32(10, 10, 10, 255));
    draw->AddLine(ImVec2(g_bar.start.x, g_bar.start.y + 1), ImVec2(end.x, g_bar.start.y + 1), IM_COL32(92, 92, 94, 255));
}

bool BottomItem(const char *glyph, const char *name, const std::string &tip, bool on, const ImVec4 *ink) {
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 min(g_bar.x, g_bar.start.y + 3), max(g_bar.x + g_bar.item, g_bar.start.y + g_bar.height - 2);
    ImGui::SetCursorScreenPos(min);
    const bool clicked = ImGui::InvisibleButton(name, ImVec2(max.x - min.x, max.y - min.y));
    const bool hovered = ImGui::IsItemHovered();
    if (on || hovered)
        draw->AddRectFilled(ImVec2(min.x + 2, min.y), ImVec2(max.x - 2, max.y), Fade(IM_COL32(255, 255, 255, on ? 38 : 24)), 4);
    const ImU32 color = ink ? ImGui::ColorConvertFloat4ToU32(*ink) : on ? IM_COL32(110, 190, 255, 255) : hovered ? IM_COL32(230, 230, 232, 255) : IM_COL32(165, 166, 170, 255);
    const float labelSize = Em() * 0.74f, glyphSize = Em() * 1.35f, middle = (min.x + max.x) / 2;
    const ImVec2 label = TextSize(g_boldFont, labelSize, name);
    const bool labelled = label.x < g_bar.item - 4 || !g_icons;
    if (g_icons) {
        const ImVec2 size = TextSize(nullptr, glyphSize, glyph);
        // the glyph hangs low in its line (SetupTheme's offset), which the 0.17 takes back
        const float y = (labelled ? min.y + Em() * 0.05f : (min.y + max.y - size.y) / 2) - glyphSize * 0.12f;
        PutText(draw, nullptr, glyphSize, ImVec2(middle - size.x / 2, y), color, glyph);
    }
    if (labelled)
        PutText(draw, g_boldFont, labelSize, ImVec2(middle - label.x / 2, max.y - label.y - 1), on || hovered ? IM_COL32_WHITE : IM_COL32(165, 166, 170, 255), name);
    Tooltip(tip);
    g_bar.x = max.x;
    return clicked;
}

void EndBottomBar() { EndBar(g_bar.start, g_bar.width, g_bar.height); }

// ---- Lists -----------------------------------------------------------------------------------

static void BeginBox(const char *id, ImVec2 padding) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(1, 1, 1, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void BeginList(const char *id) { BeginBox(id, ImVec2(1, 1)); }

void BeginCard(const char *id) { BeginBox(id, ImGui::GetStyle().WindowPadding); }

void EndList() {
    ImGui::EndChild();
    ImGui::Spacing();
}

namespace {

// A row of a list: its area, the line above it (but for the first), and blue under the mouse if it
// can be clicked. Returns whether it was.
bool Row(const char *name, bool clickable, ImVec2 &min, ImVec2 &max) {
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const bool first = ImGui::GetCursorPosY() < Em() * 0.5f;
    min = ImGui::GetCursorScreenPos();
    max = ImVec2(min.x + std::max(ImGui::GetContentRegionAvail().x, 1.0f), min.y + std::floor(Em() * 2.35f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    bool clicked = false;
    if (clickable)
        clicked = ImGui::InvisibleButton(name, ImVec2(max.x - min.x, max.y - min.y));
    else
        ImGui::Dummy(ImVec2(max.x - min.x, max.y - min.y));
    ImGui::PopStyleVar();
    if (clickable && ImGui::IsItemHovered())
        GradientRect(draw, min, max, IM_COL32(232, 243, 254, 255), ImGui::IsItemActive() ? IM_COL32(150, 200, 245, 255) : IM_COL32(210, 231, 251, 255), 9);
    if (!first)
        draw->AddLine(min, ImVec2(max.x, min.y), IM_COL32(214, 217, 222, 255));
    return clicked;
}

void RowText(ImVec2 min, ImVec2 max, const std::string &name, const std::string &value, ImU32 ink, float rightGap) {
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float pad = Em() * 0.75f, y = (min.y + max.y - Em()) / 2, start = min.x + pad + TextSize(g_boldFont, Em(), name).x + pad;
    PutText(draw, g_boldFont, Em(), ImVec2(min.x + pad, y), ink, name);
    if (value.empty())
        return;
    const float width = TextSize(nullptr, Em(), value).x, right = max.x - pad - rightGap;
    draw->PushClipRect(ImVec2(start, min.y), ImVec2(std::max(start, right + 1), max.y), true);
    PutText(draw, nullptr, Em(), ImVec2(std::max(start, right - width), y), IM_COL32(56, 84, 135, 255), value);
    draw->PopClipRect();
}

}  // namespace

void InfoRow(const std::string &name, const std::string &value) {
    ImVec2 min, max;
    Row(name.c_str(), false, min, max);
    RowText(min, max, name, value, ImGui::ColorConvertFloat4ToU32(kInk), 0);
    const float pad = Em() * 0.75f;
    if (TextSize(nullptr, Em(), value).x > max.x - min.x - TextSize(g_boldFont, Em(), name).x - pad * 3)
        Tooltip(value);   // it didn't fit
}

bool SwitchRow(const char *name, bool &on, const std::string &tip) {
    ImVec2 min, max;
    const bool clicked = Row(name, true, min, max);
    if (clicked)
        on = !on;
    RowText(min, max, name, "", ImGui::ColorConvertFloat4ToU32(kInk), 0);

    // The switch slides to its new side.
    float &shown = *ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID(), on ? 1.0f : 0.0f);
    const float target = on ? 1.0f : 0.0f, step = std::min(ImGui::GetIO().DeltaTime, 0.05f) * 8;
    shown = std::abs(target - shown) <= step ? target : shown + std::copysign(step, target - shown);
    g_moving |= shown != target;

    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float height = std::floor(Em() * 1.45f), width = std::floor(Em() * 4.2f), r = height / 2;
    const ImVec2 from(std::floor(max.x - Em() * 0.75f - width), std::floor((min.y + max.y - height) / 2)), to(from.x + width, from.y + height);
    const float knob = from.x + r + shown * (width - height);
    GradientRect(draw, from, to, IM_COL32(196, 200, 206, 255), IM_COL32(246, 247, 249, 255), r);
    if (knob > from.x + r)
        GradientRect(draw, from, ImVec2(knob + r, to.y), IM_COL32(92, 152, 22, 255), IM_COL32(160, 212, 84, 255), r);
    draw->AddRect(from, to, Fade(IM_COL32(120, 128, 140, 255)), r);
    draw->PushClipRect(from, to, true);
    const float size = Em() * 0.86f, y = (from.y + to.y - size) / 2;
    const ImVec2 onText = TextSize(g_boldFont, size, "ON"), offText = TextSize(g_boldFont, size, "OFF");
    const float room = width - height;
    PutText(draw, g_boldFont, size, ImVec2(knob - r - room / 2 - onText.x / 2 + 2, y), IM_COL32_WHITE, "ON", IM_COL32(0, 0, 0, 90), true);
    PutText(draw, g_boldFont, size, ImVec2(knob + r + room / 2 - offText.x / 2 - 2, y), IM_COL32(110, 116, 126, 255), "OFF");
    draw->PopClipRect();
    const ImVec2 k0(knob - r, from.y), k1(knob + r, to.y);
    GradientRect(draw, k0, k1, IM_COL32(222, 225, 230, 255), IM_COL32(255, 255, 255, 255), r);
    draw->AddRect(k0, k1, Fade(IM_COL32(112, 120, 132, 255)), r);
    Tooltip(tip);
    return clicked;
}

bool LinkRow(const char *name, const std::string &value, const std::string &tip, bool danger) {
    ImVec2 min, max;
    const bool clicked = Row(name, true, min, max);
    RowText(min, max, name, value, ImGui::ColorConvertFloat4ToU32(danger ? kBad : kInk), Em());
    ImDrawList *draw = ImGui::GetWindowDrawList();   // the grey arrow that says it leads somewhere
    const float s = Em() * 0.27f, x = max.x - Em() * 0.85f, y = (min.y + max.y) / 2;
    const ImVec2 arrow[] = {ImVec2(x - s, y - s), ImVec2(x, y), ImVec2(x - s, y + s)};
    draw->AddPolyline(arrow, 3, Fade(IM_COL32(140, 146, 156, 255)), Em() * 0.14f);
    Tooltip(tip);
    return clicked;
}

// ---- Alerts ----------------------------------------------------------------------------------

static float AlertWidth() { return Em() * 21; }

bool BeginAlert(const char *title) {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Em() * 1.1f, Em() * 1.0f));
    const bool open = ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                                                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    if (!open)
        return false;

    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetWindowPos(), size = ImGui::GetWindowSize(), max(min.x + size.x, min.y + size.y);
    const float rounding = Em() * 0.8f;
    draw->PushClipRectFullScreen();
    GradientRect(draw, min, max, IM_COL32(40, 58, 108, 255), IM_COL32(22, 36, 78, 255), rounding, 0, 0.95f);
    GradientRect(draw, ImVec2(min.x + 2, min.y + 2), ImVec2(max.x - 2, min.y + std::min(Em() * 2.2f, size.y / 2)), IM_COL32_WHITE, IM_COL32_WHITE, rounding,
                 ImDrawFlags_RoundCornersTop, 0.17f);   // the shine along the top
    draw->AddRect(min, max, IM_COL32(225, 231, 242, 235), rounding, 2);
    draw->PopClipRect();

    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    g_onDark = true;
    ImGui::Dummy(ImVec2(AlertWidth(), 0));
    const std::string shown = Shown(title);
    const ImVec2 at = ImGui::GetCursorScreenPos(), text = TextSize(g_boldFont, Em() * 1.12f, shown);
    PutText(draw, g_boldFont, Em() * 1.12f, ImVec2((min.x + max.x - text.x) / 2, at.y), IM_COL32_WHITE, shown, IM_COL32(0, 0, 0, 150), true);
    ImGui::Dummy(ImVec2(AlertWidth(), text.y));
    return true;
}

void EndAlert() {
    g_onDark = false;
    ImGui::PopStyleColor();
    ImGui::EndPopup();
}

void AlertText(const std::string &text) {   // centred, line by line
    ImFont *font = ImGui::GetFont();
    const char *at = text.c_str(), *end = at + text.size();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2));
    while (at < end) {
        const char *newline = std::find(at, end, '\n');
        const char *stop = std::min(font->CalcWordWrapPosition(Em(), at, end, AlertWidth()), newline);
        const std::string line(at, stop);
        CenterRow(TextSize(font, Em(), line).x);
        ImGui::TextUnformatted(line.c_str());
        for (at = stop; at < end && (*at == ' ' || *at == '\n'); at++)
            if (*at == '\n') {
                at++;
                break;
            }
    }
    ImGui::PopStyleVar();
    ImGui::Spacing();
}

bool AlertInput(const char *id, std::string &text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kInk);
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(AlertWidth());
    const bool enter = ImGui::InputText(id, &text, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    ImGui::PopStyleColor();
    return enter;
}

int AlertButtons(const std::vector<std::pair<std::string, Look>> &buttons) {
    const float gap = ImGui::GetStyle().ItemSpacing.x, width = std::floor((AlertWidth() - gap * (buttons.size() - 1)) / buttons.size());
    int clicked = -1;
    for (int i = 0; i < int(buttons.size()); i++) {
        if (i > 0)
            ImGui::SameLine();
        if (Button(buttons[i].first.c_str(), ImVec2(width, Em() * 2.2f), buttons[i].second))
            clicked = i;
    }
    return clicked;
}

// ---- The drum wheel --------------------------------------------------------------------------

void DrumPicker(const char *id, const std::vector<WheelRow> &rows, int &selected, Drum &drum, float width, int visibleRows) {
    const int count = int(rows.size());
    if (count == 0)
        return;
    const float fontSize = std::floor(Em() * 1.35f), rowHeight = std::floor(fontSize * 1.6f), height = rowHeight * visibleRows;
    const float radius = height / 2;   // of the cylinder, so its visible half fills the wheel
    const float frame = std::floor(Em() * 0.55f);   // the dark case around it
    const ImGuiIO &io = ImGui::GetIO();
    const float dt = std::min(io.DeltaTime, 0.05f);
    const ImVec2 caseMin = ImGui::GetCursorScreenPos(), caseMax(caseMin.x + width, caseMin.y + height + frame * 2);
    const ImVec2 min(caseMin.x + frame, caseMin.y + frame), max(caseMax.x - frame, caseMax.y - frame);
    const float centerY = (min.y + max.y) / 2;

    const auto turnTo = [&](float row) {
        drum.target = row;
        drum.pull = Drum::kBriskPull;
    };
    if (selected != drum.chosen)   // chosen from outside (a new device): turn to it
        turnTo(float(selected));

    ImGui::InvisibleButton(id, ImVec2(width, caseMax.y - caseMin.y));
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated()) {
        drum.dragging = true;
        drum.dragged = false;
        drum.velocity = 0;
        drum.pressedAt = io.MousePos.y;
    }
    if (drum.dragging && ImGui::IsItemActive()) {
        // Dragging turns it under the mouse; the speed of the last 50 ms carries on when let go.
        const float moved = io.MouseDelta.y / rowHeight;
        drum.position = std::clamp(drum.position - moved, -0.4f, count - 0.6f);
        if (dt > 0)
            drum.velocity += (-moved / dt - drum.velocity) * (1 - std::exp(-dt / 0.05f));
        drum.dragged |= std::abs(io.MousePos.y - drum.pressedAt) > 4;
    }
    if (ImGui::IsItemDeactivated()) {
        drum.dragging = false;
        if (drum.dragged) {   // let go: aim for the row it would coast to
            drum.pull = std::abs(drum.velocity) > 2 ? Drum::kFlingPull : Drum::kBriskPull;
            drum.target = std::round(drum.position + drum.velocity / drum.pull);
        } else {               // a click: turn to the row under the mouse
            const float s = std::clamp((io.MousePos.y - centerY) / radius, -0.99f, 0.99f);
            turnTo(std::round(drum.position + std::asin(s) * radius / rowHeight));
            drum.velocity = 0;
        }
    }
    if (hovered && io.MouseWheel != 0)
        turnTo(std::round(drum.target) - io.MouseWheel);
    if (hovered && ImGui::IsKeyPressed(ImGuiKey_UpArrow))
        turnTo(std::round(drum.target) - 1);
    if (hovered && ImGui::IsKeyPressed(ImGuiKey_DownArrow))
        turnTo(std::round(drum.target) + 1);

    // Everything but a drag is one motion: a critically damped spring toward the target, solved
    // exactly so that it's the same at any frame rate. Its speed never jumps, and a fling, aimed at
    // where it would coast to, slows down evenly from the moment it's let go until it rests on a row.
    if (!drum.dragging) {
        drum.target = std::clamp(drum.target, 0.0f, float(count - 1));
        const float offset = drum.position - drum.target;
        const float carried = (drum.velocity + drum.pull * offset) * dt, decay = std::exp(-drum.pull * dt);
        drum.velocity = (drum.velocity - drum.pull * carried) * decay;
        drum.position = drum.target + (offset + carried) * decay;
        if (std::abs(drum.position - drum.target) < 0.002f && std::abs(drum.velocity) < 0.02f) {
            drum.position = drum.target;
            drum.velocity = 0;
        }
    }
    selected = std::clamp(int(std::lround(drum.position)), 0, count - 1);
    drum.chosen = selected;

    // The case, then the white cylinder, its rows, its shade, and the glass over the chosen one.
    ImDrawList *draw = ImGui::GetWindowDrawList();
    GlossRect(draw, caseMin, caseMax, Em() * 0.5f, {IM_COL32(152, 156, 172, 255), IM_COL32(74, 78, 96, 255), IM_COL32(48, 51, 68, 255), IM_COL32(38, 40, 54, 255), IM_COL32(24, 26, 36, 255)});
    draw->AddRectFilled(min, max, IM_COL32(252, 252, 254, 255), 3);
    draw->PushClipRect(min, max, true);
    const float pad = Em() * 1.1f;
    // Rows glide between pixels while it turns (snapped, they'd crawl in visible steps as it slows
    // down), and sit sharply on a pixel at rest.
    const bool moving = drum.Moving();
    const auto pixel = [&](float y) { return moving ? y : std::floor(y); };
    for (int i = 0; i < count; i++) {
        const float angle = (i - drum.position) * rowHeight / radius;   // around the cylinder
        if (std::abs(angle) > 1.5f)
            continue;
        const float facing = std::cos(angle);   // 1 facing you, toward 0 at the top and bottom
        const float y = centerY + radius * std::sin(angle);
        const int alpha = int(255 * std::pow(facing, 1.2f));
        const float size = std::max(4.0f, moving ? fontSize * (0.72f + 0.28f * facing) : std::floor(fontSize * (0.72f + 0.28f * facing)));
        const ImVec2 label = TextSize(g_boldFont, size, rows[i].label), detail = TextSize(nullptr, size * 0.74f, rows[i].detail);
        const char *text = rows[i].label.c_str(), *note = rows[i].detail.c_str();
        draw->AddText(g_boldFont, size, ImVec2(min.x + pad * 1.6f, pixel(y - label.y / 2)), i == selected ? IM_COL32(16, 18, 24, alpha) : IM_COL32(60, 64, 74, alpha), text);
        draw->AddText(ImGui::GetFont(), size * 0.74f, ImVec2(max.x - pad - detail.x, pixel(y - detail.y / 2)), IM_COL32(110, 116, 128, alpha), note);
        if (rows[i].tested)
            draw->AddCircleFilled(ImVec2(min.x + pad * 0.8f, y), size * 0.15f, IM_COL32(88, 160, 24, alpha));
    }
    const ImU32 shade = IM_COL32(28, 32, 52, 190), clear = IM_COL32(28, 32, 52, 0), faint = IM_COL32(28, 32, 52, 60);
    const float dark = height * 0.12f, fade = height * 0.40f;
    draw->AddRectFilledMultiColor(min, ImVec2(max.x, min.y + dark), shade, shade, faint, faint);
    draw->AddRectFilledMultiColor(ImVec2(min.x, min.y + dark), ImVec2(max.x, min.y + fade), faint, faint, clear, clear);
    draw->AddRectFilledMultiColor(ImVec2(min.x, max.y - fade), ImVec2(max.x, max.y - dark), clear, clear, faint, faint);
    draw->AddRectFilledMultiColor(ImVec2(min.x, max.y - dark), max, faint, faint, shade, shade);
    const ImVec2 bandMin(min.x, std::floor(centerY - rowHeight / 2)), bandMax(max.x, std::floor(centerY + rowHeight / 2));
    const float bandMiddle = std::floor(centerY);
    draw->AddRectFilledMultiColor(bandMin, ImVec2(bandMax.x, bandMiddle), IM_COL32(214, 220, 244, 120), IM_COL32(214, 220, 244, 120), IM_COL32(150, 162, 212, 90), IM_COL32(150, 162, 212, 90));
    draw->AddRectFilled(ImVec2(bandMin.x, bandMiddle), bandMax, IM_COL32(104, 118, 180, 84));
    draw->AddRect(ImVec2(bandMin.x - 2, bandMin.y), ImVec2(bandMax.x + 2, bandMax.y), IM_COL32(104, 112, 150, 220));
    draw->PopClipRect();
    draw->AddRect(min, max, IM_COL32(20, 22, 32, 255), 3);
    if (hovered)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (count > 1)
        Tooltip("Scroll, drag or click to choose. A green dot marks a version tested to run well.");
}
