// The app's look: classic iOS (pinstripes, white lists, glossy buttons, blue bars) inside a frame like the
// old VirtualBox Manager's (a toolbar of big colour icons). Widgets drawn with Dear ImGui; no app logic.
#pragma once

#include "common.h"

#include "imgui.h"

// ---- Colours and fonts -----------------------------------------------------------------------

inline const ImVec4 kInk(0.13f, 0.15f, 0.19f, 1);      // text
inline const ImVec4 kDim(0.38f, 0.42f, 0.49f, 1);      // secondary text
inline const ImVec4 kAccent(0.13f, 0.38f, 0.72f, 1);
inline const ImVec4 kGood(0.20f, 0.52f, 0.05f, 1);
inline const ImVec4 kWarn(0.71f, 0.40f, 0.00f, 1);
inline const ImVec4 kBad(0.77f, 0.12f, 0.10f, 1);

extern ImFont *g_boldFont, *g_lightFont;   // besides ImGui's default font, at any size
extern bool g_icons;                       // Windows has the font the icons below come from
extern bool g_moving;                      // set by a widget in motion: the next frame must follow at once

// Loads the fonts and sets ImGui's style, for a display scale (1 = 96 dpi).
void SetupTheme(float scale);

// Icons: glyphs of Windows' Segoe MDL2 Assets font, merged into the fonts.
namespace icon {
inline const char *const kRotate = "\xEE\x9E\xAD", *const kPause = "\xEE\x9D\xA9", *const kPlay = "\xEE\x9D\xA8",
                  *const kCamera = "\xEE\x9C\xA2", *const kRecord = "\xEE\x9F\x88", *const kFullscreen = "\xEE\x9D\x80",
                  *const kSave = "\xEE\x9D\x8E", *const kLoad = "\xEE\xA0\x9C", *const kVolume = "\xEE\x9D\xA7",
                  *const kMute = "\xEE\x9D\x8F", *const kGlobe = "\xEE\x9D\xB4", *const kLock = "\xEE\x9C\xAE",
                  *const kStop = "\xEE\x9F\xA8", *const kCode = "\xEE\xA5\x83", *const kLeft = "\xEE\x9D\xAB",
                  *const kRight = "\xEE\x9D\xAC", *const kEdit = "\xEE\x9C\x8F";
}

// ---- Drawing ---------------------------------------------------------------------------------

// Text of any font and size (pixels), `emboss` being the shadow one pixel below it (above, if up).
void PutText(ImDrawList *draw, ImFont *font, float size, ImVec2 at, ImU32 color, const std::string &text, ImU32 emboss = 0,
             bool up = false);
ImVec2 TextSize(ImFont *font, float size, const std::string &text);

void GradientRect(ImDrawList *draw, ImVec2 min, ImVec2 max, ImU32 top, ImU32 bottom, float rounding = 0,
                  ImDrawFlags corners = 0, float alpha = 1);
void Pinstripes(ImDrawList *draw, ImVec2 min, ImVec2 max);   // the background of iOS's grouped lists

// ---- Text ------------------------------------------------------------------------------------

void DimText(const std::string &text);
void WrappedText(const std::string &text, ImVec4 color);
void Heading(const std::string &text);                      // over a list, on the pinstripes
void Footer(const std::string &text);                       // under a list: small and wrapped
void Tooltip(const std::string &text);                      // for the last item, even if it's disabled
void CenterRow(float width);                                // centres what comes next, `width` pixels wide

// ---- Buttons ---------------------------------------------------------------------------------

enum class Look {
    Plain,     // silver
    Primary,   // green: what a page is for
    Danger,    // red
    Blue,      // blue: a button that's on
    Glass,     // see-through, for alerts
};
bool Button(const char *label, ImVec2 size = ImVec2(0, 0), Look look = Look::Plain);
bool Button(const char *label, bool enabled);
bool SmallButton(const char *label);
float ButtonWidth(const char *label);

// A button with an icon (or `name`, without the icon font), blue while `on`.
bool IconButton(const char *glyph, const char *name, const std::string &tip, bool on = false);

// One of `names` is chosen: iOS's segmented control. Returns whether `chosen` changed.
bool Segmented(const char *id, const std::vector<std::string> &names, int &chosen, const std::vector<std::string> &tips = {});

// ---- Bars, each across the whole width at the cursor ------------------------------------------

// iOS's navigation bar: the title, `detail` at its right end, and a back button if `back` names where
// it leads. Returns whether that was clicked.
bool NavBar(const std::string &title, const std::string &detail = "", const std::string &back = "");

// VirtualBox's toolbar: colour icons (resources\icons\<picture>.svg) with their names below.
void BeginToolbar();
bool ToolbarButton(const char *picture, const char *name, const std::string &tip, bool enabled = true);
void ToolbarSeparator();
void EndToolbar();

// iOS's black tab bar: `count` icons with their names, which go when it's too narrow for them. `on`
// lights an item up, and `ink` colours it.
void BeginBottomBar(int count);
bool BottomItem(const char *glyph, const char *name, const std::string &tip, bool on = false, const ImVec4 *ink = nullptr);
void EndBottomBar();
float BottomBarHeight();

// Ends a bar drawn at `start`: takes its space and puts the cursor right below it.
void EndBar(ImVec2 start, float width, float height);

// ---- Lists: iOS's white rounded groups --------------------------------------------------------

void BeginList(const char *id);
void BeginCard(const char *id);   // the same white box with a margin, for anything but rows
void EndList();                   // ends both
void InfoRow(const std::string &name, const std::string &value);
bool SwitchRow(const char *name, bool &on, const std::string &tip = "");      // whether it was switched
bool LinkRow(const char *name, const std::string &value = "", const std::string &tip = "", bool danger = false);

// ---- Alerts: iOS's blue glass boxes ------------------------------------------------------------

// A modal box. Open it with ImGui::OpenPopup(title); when this returns true, fill it and call EndAlert.
bool BeginAlert(const char *title);
void AlertText(const std::string &text);
bool AlertInput(const char *id, std::string &text);         // a text box; true when Enter is pressed
// A row of equal buttons; returns the clicked one, or -1.
int AlertButtons(const std::vector<std::pair<std::string, Look>> &buttons);
void EndAlert();

// ---- The drum wheel ----------------------------------------------------------------------------

// A wheel's motion, kept between frames.
struct Drum {
    static constexpr float kBriskPull = 16, kFlingPull = 6;

    float position = 0;        // the row at its centre (between two while it turns)
    float target = 0;          // the row it's turning to
    float velocity = 0;        // rows per second
    float pull = kBriskPull;   // how hard the target draws it (1/s)
    bool dragging = false, dragged = false;
    float pressedAt = 0;       // where the mouse went down (y)
    int chosen = -1;           // the row it last reported

    bool Moving() const { return dragging || position != target || velocity != 0; }
};

struct WheelRow {
    std::string label, detail;   // "iOS 4.2.1", "8C148"
    bool tested = false;         // marked with a green dot
};

// iOS's picker wheel: the rows sit on a turning cylinder, and the one under the glass is chosen. It
// turns with the mouse wheel, by dragging (it coasts a little when let go, then settles on a row), by
// clicking a row, and with Up and Down while the mouse is over it. `selected` is the chosen row, in
// and out.
void DrumPicker(const char *id, const std::vector<WheelRow> &rows, int &selected, Drum &drum, float width,
                int visibleRows = 7);
