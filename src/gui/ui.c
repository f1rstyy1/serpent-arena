#include "gui/ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum { UI_FONT_PX = 64, UI_WRAP_LINE = 256 };

static const float UI_SPACING_RATIO = 0.02f;
static const float UI_ROUNDNESS = 0.25f;
static const int UI_SEGMENTS = 8;

static Font g_regular;
static Font g_bold;
static bool g_loaded_regular = false;
static bool g_loaded_bold = false;

/* First existing file wins; NULL-terminated list. */
static bool load_first(const char *const *paths, Font *out)
{
    for (size_t i = 0; paths[i] != NULL; ++i) {
        if (FileExists(paths[i])) {
            Font font = LoadFontEx(paths[i], UI_FONT_PX, NULL, 0);
            if (font.texture.id != 0) {
                GenTextureMipmaps(&font.texture);
                SetTextureFilter(font.texture, TEXTURE_FILTER_TRILINEAR);
                *out = font;
                return true;
            }
        }
    }
    return false;
}

void ui_init(void)
{
    static const char *const regular[] = {
        "/System/Library/Fonts/Supplemental/Verdana.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
        NULL};
    static const char *const bold[] = {
        "/System/Library/Fonts/Supplemental/Arial Rounded Bold.ttf",
        "/System/Library/Fonts/Supplemental/Verdana Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
        NULL};
    g_loaded_regular = load_first(regular, &g_regular);
    if (!g_loaded_regular) {
        g_regular = GetFontDefault();
    }
    g_loaded_bold = load_first(bold, &g_bold);
    if (!g_loaded_bold) {
        g_bold = g_regular;
    }
}

void ui_shutdown(void)
{
    if (g_loaded_bold) {
        UnloadFont(g_bold);
    }
    if (g_loaded_regular) {
        UnloadFont(g_regular);
    }
    g_loaded_regular = g_loaded_bold = false;
}

static Font font_for(bool bold)
{
    return bold ? g_bold : g_regular;
}

void ui_text(const char *text, float x, float y, float size, Color color, bool bold)
{
    DrawTextEx(font_for(bold), text, (Vector2){roundf(x), roundf(y)}, size,
               size * UI_SPACING_RATIO, color);
}

Vector2 ui_measure(const char *text, float size, bool bold)
{
    return MeasureTextEx(font_for(bold), text, size, size * UI_SPACING_RATIO);
}

void ui_text_centered(const char *text, float center_x, float y, float size, Color color,
                      bool bold)
{
    const Vector2 extent = ui_measure(text, size, bold);
    ui_text(text, center_x - extent.x / 2.0f, y, size, color, bold);
}

float ui_text_wrapped(const char *text, float x, float y, float width, float size, Color color)
{
    const float line_height = size * 1.35f;
    char line[UI_WRAP_LINE] = "";
    float used = 0.0f;
    const char *cursor = text;

    while (*cursor != '\0') {
        /* Next word (including a forced break on '\n'). */
        const char *end = cursor;
        while (*end != '\0' && *end != ' ' && *end != '\n') {
            ++end;
        }
        char candidate[UI_WRAP_LINE];
        const int word_len = (int)(end - cursor);
        snprintf(candidate, sizeof candidate, "%s%s%.*s", line, line[0] != '\0' ? " " : "",
                 word_len, cursor);
        if (line[0] != '\0' && ui_measure(candidate, size, false).x > width) {
            ui_text(line, x, y + used, size, color, false);
            used += line_height;
            snprintf(line, sizeof line, "%.*s", word_len, cursor);
        } else {
            snprintf(line, sizeof line, "%s", candidate);
        }
        if (*end == '\n') {
            ui_text(line, x, y + used, size, color, false);
            used += line_height;
            line[0] = '\0';
        }
        cursor = *end == '\0' ? end : end + 1;
    }
    if (line[0] != '\0') {
        ui_text(line, x, y + used, size, color, false);
        used += line_height;
    }
    return used;
}

void ui_panel(Rectangle rect)
{
    const float roundness = 16.0f / fminf(rect.width, rect.height);
    DrawRectangleRounded(rect, roundness, UI_SEGMENTS, UI_PANEL);
    DrawRectangleRoundedLines(rect, roundness, UI_SEGMENTS, UI_PANEL_EDGE);
}

bool ui_button(Rectangle rect, const char *label, Color color, bool enabled)
{
    const bool hover = enabled && CheckCollisionPointRec(GetMousePosition(), rect);
    const bool pressed = hover && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    Color fill = enabled ? color : Fade(UI_MUTED, 0.35f);
    if (hover) {
        fill = ColorBrightness(fill, pressed ? -0.15f : 0.12f);
        SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
    }
    Rectangle body = rect;
    if (pressed) {
        body.y += 1.0f;
    }
    DrawRectangleRounded(body, UI_ROUNDNESS, UI_SEGMENTS, fill);
    const float size = fminf(22.0f, rect.height * 0.45f);
    const Vector2 extent = ui_measure(label, size, true);
    ui_text(label, body.x + (body.width - extent.x) / 2.0f, body.y + (body.height - extent.y) / 2.0f,
            size, enabled ? UI_BG : UI_MUTED, true);
    return hover && IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
}

static void field_edit(ui_field *field)
{
    size_t length = strlen(field->text);
    for (int ch = GetCharPressed(); ch != 0; ch = GetCharPressed()) {
        const bool printable = ch >= 32 && ch < 127;
        const bool allowed = field->digits_only ? (ch >= '0' && ch <= '9') : printable;
        if (allowed && length < field->max_len && length + 1 < UI_FIELD_CAP) {
            field->text[length++] = (char)ch;
            field->text[length] = '\0';
        }
    }
    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && length > 0) {
        field->text[--length] = '\0';
    }
    const bool command = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER) ||
                         IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    if (command && IsKeyPressed(KEY_V)) {
        const char *clip = GetClipboardText();
        for (size_t i = 0; clip != NULL && clip[i] != '\0' && length < field->max_len; ++i) {
            const char ch = clip[i];
            const bool ok = field->digits_only ? (ch >= '0' && ch <= '9') : (ch >= 33 && ch < 127);
            if (ok) {
                field->text[length++] = ch;
            }
        }
        field->text[length] = '\0';
    }
}

bool ui_text_field(ui_field *field, Rectangle rect, const char *label, bool focused)
{
    ui_text(label, rect.x, rect.y - 24.0f, 17.0f, UI_MUTED, false);

    const bool hover = CheckCollisionPointRec(GetMousePosition(), rect);
    if (hover) {
        SetMouseCursor(MOUSE_CURSOR_IBEAM);
    }
    DrawRectangleRounded(rect, UI_ROUNDNESS, UI_SEGMENTS, UI_BG);
    DrawRectangleRoundedLines(rect, UI_ROUNDNESS, UI_SEGMENTS, focused ? UI_ACCENT : UI_PANEL_EDGE);

    if (focused) {
        field_edit(field);
    }
    const float size = 22.0f;
    const float text_y = rect.y + (rect.height - size) / 2.0f;
    ui_text(field->text, rect.x + 14.0f, text_y, size, UI_TEXT, false);
    if (focused && fmod(GetTime(), 1.0) < 0.55) {
        const float caret_x = rect.x + 15.0f + ui_measure(field->text, size, false).x;
        DrawRectangleRec((Rectangle){caret_x, text_y, 2.0f, size}, UI_ACCENT);
    }
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

Color ui_player_color(uint8_t player_id)
{
    static const Color palette[] = {
        {74, 222, 128, 255},  /* green  */
        {96, 165, 250, 255},  /* blue   */
        {251, 191, 36, 255},  /* amber  */
        {244, 114, 182, 255}, /* pink   */
        {167, 139, 250, 255}, /* violet */
        {34, 211, 238, 255},  /* cyan   */
        {251, 146, 60, 255},  /* orange */
        {163, 230, 53, 255},  /* lime   */
    };
    return palette[player_id % (sizeof palette / sizeof palette[0])];
}
