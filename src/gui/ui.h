/**
 * @file ui.h
 * @brief Tiny immediate-mode widget kit on top of raylib (theme, text,
 *        buttons, text fields). Everything is drawn every frame; widgets
 *        keep no hidden state apart from the field buffers the caller owns.
 */
#ifndef SA_GUI_UI_H
#define SA_GUI_UI_H

#include <raylib.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Colour theme (dark). */
#define UI_BG ((Color){12, 16, 26, 255})
#define UI_PANEL ((Color){22, 29, 45, 255})
#define UI_PANEL_EDGE ((Color){44, 56, 84, 255})
#define UI_TEXT ((Color){230, 234, 242, 255})
#define UI_MUTED ((Color){138, 148, 168, 255})
#define UI_ACCENT ((Color){74, 222, 128, 255})
#define UI_ACCENT_2 ((Color){96, 165, 250, 255})
#define UI_DANGER ((Color){248, 113, 113, 255})
#define UI_FOOD ((Color){244, 63, 94, 255})

enum { UI_FIELD_CAP = 64 };

/** A single-line text input. The caller owns it and keeps it between frames. */
typedef struct ui_field {
    char text[UI_FIELD_CAP];
    size_t max_len;   /**< Visible characters allowed (< UI_FIELD_CAP). */
    bool digits_only; /**< Accept 0-9 only (port numbers). */
} ui_field;

/** Loads fonts (a system TTF if available, raylib's built-in font otherwise). */
void ui_init(void);
void ui_shutdown(void);

void ui_text(const char *text, float x, float y, float size, Color color, bool bold);
Vector2 ui_measure(const char *text, float size, bool bold);
void ui_text_centered(const char *text, float center_x, float y, float size, Color color,
                      bool bold);
/** Word-wraps @p text into @p width; returns the height used. */
float ui_text_wrapped(const char *text, float x, float y, float width, float size, Color color);

void ui_panel(Rectangle rect);

/** A clickable button; returns true on the frame it is clicked. */
bool ui_button(Rectangle rect, const char *label, Color color, bool enabled);

/**
 * Draws and edits @p field. Clicking it gives it focus; typing edits it
 * while @p focused is true.
 * @return true if the field was clicked this frame (caller moves focus).
 */
bool ui_text_field(ui_field *field, Rectangle rect, const char *label, bool focused);

/** Distinct, colour-blind-friendly-ish colour per player id. */
Color ui_player_color(uint8_t player_id);

#endif /* SA_GUI_UI_H */
