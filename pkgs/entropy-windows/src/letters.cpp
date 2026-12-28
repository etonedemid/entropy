#include "letters.hpp"
#include "state.hpp"

#include <cairo/cairo.h>
#include <pango/pangocairo.h>

namespace Entropy {
    template <auto fn>
    struct SFree {
        void operator()(auto* p) const {
            fn(p);
        }
    };
    using Surface   = std::unique_ptr<cairo_surface_t, SFree<cairo_surface_destroy>>;
    using Pen       = std::unique_ptr<cairo_t, SFree<cairo_destroy>>;
    using Lettering = std::unique_ptr<PangoLayout, SFree<g_object_unref>>;
    using Context   = std::unique_ptr<PangoContext, SFree<g_object_unref>>;
    using Font      = std::unique_ptr<PangoFontDescription, SFree<pango_font_description_free>>;
    using Options   = std::unique_ptr<cairo_font_options_t, SFree<cairo_font_options_destroy>>;
    using Metrics   = std::unique_ptr<PangoFontMetrics, SFree<pango_font_metrics_unref>>;
    using Chars     = std::unique_ptr<gchar, SFree<g_free>>;

    static int px(double v, float scale) {
        return sc<int>(std::lround(v * scale));
    }

    static void ink(cairo_t* pen, const CHyprColor& c) {
        cairo_set_source_rgba(pen, c.r, c.g, c.b, c.a);
    }

    // Nothing when there was no memory for the picture, or no picture is that large.
    static SP<Render::ITexture> upload(cairo_surface_t* surface) {
        if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS)
            return nullptr;
        cairo_surface_flush(surface);
        auto tex = g_pHyprRenderer->createTexture(surface);
        if (tex)
            tex->magFilter = tex->minFilter = GL_NEAREST;
        return tex;
    }

    // The font at one size, with where its letters stand.
    struct SFace {
        Context     context;
        std::string family;
        int         size = 0, ascent = 0, height = 0, advance = 0;
    };

    static SFace& face(float scale) {
        static SFace f;
        const auto   FAMILY = settings.font->value();
        const int    SIZE   = std::max(4, px(sc<double>(settings.fontSize->value()), scale));
        if (f.context && f.size == SIZE && f.family == FAMILY)
            return f;

        f.family = FAMILY;
        f.size   = SIZE;
        f.context.reset(pango_font_map_create_context(pango_cairo_font_map_get_default()));

        // No smoothing and no hinting: at 20 px the letters' strokes are whole pixels by themselves.
        const Options OPTIONS{cairo_font_options_create()};
        cairo_font_options_set_antialias(OPTIONS.get(), CAIRO_ANTIALIAS_NONE);
        cairo_font_options_set_hint_style(OPTIONS.get(), CAIRO_HINT_STYLE_NONE);
        cairo_font_options_set_hint_metrics(OPTIONS.get(), CAIRO_HINT_METRICS_ON);
        pango_cairo_context_set_font_options(f.context.get(), OPTIONS.get());
        pango_context_set_round_glyph_positions(f.context.get(), TRUE);

        const Font DESC{pango_font_description_from_string(FAMILY.c_str())};
        pango_font_description_set_absolute_size(DESC.get(), sc<double>(SIZE) * PANGO_SCALE);
        pango_context_set_font_description(f.context.get(), DESC.get());

        const Metrics METRICS{pango_context_get_metrics(f.context.get(), DESC.get(), nullptr)};
        f.ascent  = PANGO_PIXELS(pango_font_metrics_get_ascent(METRICS.get()));
        f.height  = f.ascent + PANGO_PIXELS(pango_font_metrics_get_descent(METRICS.get()));
        f.advance = std::max(1, PANGO_PIXELS(pango_font_metrics_get_approximate_char_width(METRICS.get())));
        return f;
    }

    // Titles come from anywhere: broken UTF-8, line breaks, a whole page of text.
    static std::string clean(const std::string& s) {
        const Chars       VALID{g_utf8_make_valid(s.c_str(), sc<gssize>(std::min<size_t>(s.size(), 1024)))};
        const std::string text = VALID.get();
        std::string       out;
        for (size_t i = 0, n = 0; i < text.size(); i += n) {
            n            = sc<size_t>(g_utf8_skip[sc<guchar>(text.at(i))]);
            const auto C = g_utf8_get_char(&text.at(i));
            if (g_unichar_iscntrl(C) || C == 0x2028 || C == 0x2029)
                out += ' ';
            else
                out.append(text, i, n);
        }
        const auto FROM = out.find_first_not_of(' ');
        return FROM == std::string::npos ? "" : out.substr(FROM, out.find_last_not_of(' ') - FROM + 1);
    }

    static void write(PangoLayout* layout, const std::string& text) {
        pango_layout_set_text(layout, text.c_str(), sc<int>(text.size()));
    }

    static int widthOf(PangoLayout* layout) {
        int w = 0;
        pango_layout_get_pixel_size(layout, &w, nullptr);
        return w;
    }

    // Whether a line of text runs from left to right all the way, as its place on the screen says then.
    static bool onlyRightwards(PangoLayout* layout) {
        const auto* const LINE = pango_layout_get_line_readonly(layout, 0);
        for (const GSList* at = LINE ? LINE->runs : nullptr; at; at = at->next) {
            if (sc<const PangoGlyphItem*>(at->data)->item->analysis.level % 2)
                return false;
        }
        return LINE;
    }

    // A line of text no wider than `room`; what does not fit ends in three dots.
    static Lettering line(SFace& f, const std::string& text, int room) {
        Lettering layout{pango_layout_new(f.context.get())};
        pango_layout_set_single_paragraph_mode(layout.get(), TRUE);
        write(layout.get(), text);
        if (widthOf(layout.get()) <= room)
            return layout;

        // Where the text can be cut, in bytes: between letters, not before an accent.
        std::vector<size_t> cuts;
        int                 count = 0;
        const auto* const   MARKS = pango_layout_get_log_attrs_readonly(layout.get(), &count);
        const std::span     ATTRS{MARKS, sc<size_t>(std::max(count, 0))};
        for (size_t i = 0, letter = 0; i < text.size() && letter < ATTRS.size(); i += sc<size_t>(g_utf8_skip[sc<guchar>(text.at(i))]), letter++) {
            if (!letter || ATTRS[letter].is_cursor_position)
                cuts.push_back(i);
        }
        const bool SIMPLE = onlyRightwards(layout.get());
        int        index = 0, trailing = 0;
        if (SIMPLE)
            pango_layout_line_x_to_index(pango_layout_get_line_readonly(layout.get(), 0), std::max(0, room - 3 * f.advance) * PANGO_SCALE, &index, &trailing);

        const auto cut = [&](size_t end) {
            while (end > 0 && text.at(end - 1) == ' ')
                end--;
            write(layout.get(), text.substr(0, end) + "...");
            return widthOf(layout.get()) <= room;
        };
        auto after = std::ranges::upper_bound(cuts, sc<size_t>(std::max(index, 0)));
        if (SIMPLE && cut(after == cuts.begin() ? 0 : *std::prev(after)))
            return layout;

        // Hebrew and Arabic run the other way, and mixed with ours a line folds back on itself: the place on the screen says
        // nothing about the place in the text. So the longest beginning that fits is looked for by trying.
        size_t fits = 0, over = cuts.size();
        while (over - fits > 1) {
            const size_t MIDDLE = fits + (over - fits) / 2;
            (cut(cuts.at(MIDDLE)) ? fits : over) = MIDDLE;
        }
        cut(cuts.empty() ? 0 : cuts.at(fits));
        return layout;
    }

    // Through a mask, so that an emoji is a shape in our color and not a sticker in its own.
    static void put(cairo_t* pen, SFace& f, PangoLayout* layout, int x, int top, int height, const CHyprColor& color) {
        const int     W = widthOf(layout);
        if (W < 1)
            return;
        const Surface MASK{cairo_image_surface_create(CAIRO_FORMAT_A8, W + f.advance, height)};
        const Pen     INTO{cairo_create(MASK.get())};
        cairo_move_to(INTO.get(), 0, top + f.ascent - PANGO_PIXELS(pango_layout_get_baseline(layout)));
        pango_cairo_show_layout(INTO.get(), layout);
        cairo_surface_flush(MASK.get());
        ink(pen, color);
        cairo_mask_surface(pen, MASK.get(), x, 0);
    }

    SDrawnLabel drawLabel(const SLabel& label, int height) {
        auto&      f    = face(label.scale);
        const int  CELL = f.advance, HALF = std::max(1, CELL / 2);
        const int  LEFT = 2 * CELL;
        const auto TAG = clean(label.tag), TITLE = clean(label.title);
        if (label.width < LEFT + 4 * CELL)
            return {};

        // The tag may take half the room when the title needs the other half.
        const int  ROOM = label.width - LEFT;
        const auto NAME = line(f, TAG, TITLE.empty() ? ROOM - 2 * HALF : std::max(ROOM / 2, 4 * CELL));
        const int  NAMEW = TAG.empty() ? 0 : widthOf(NAME.get()) + 2 * HALF;
        const int  X     = LEFT + (NAMEW ? NAMEW + CELL : 0);
        const auto REST  = line(f, TITLE, std::max(0, label.width - X));
        const bool FITS  = !TITLE.empty() && label.width - X >= 4 * CELL;
        const int  WIDTH = std::max(LEFT + NAMEW, FITS ? X + widthOf(REST.get()) : 0) + CELL;
        const int  TOP   = (height - f.height) / 2;

        const Surface SURFACE{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, WIDTH, height)};
        if (cairo_surface_status(SURFACE.get()) != CAIRO_STATUS_SUCCESS)
            return {};
        const Pen PEN{cairo_create(SURFACE.get())};
        cairo_set_antialias(PEN.get(), CAIRO_ANTIALIAS_NONE);

        const CHyprColor DIM{sc<uint64_t>(settings.dim->value())}, PALE{sc<uint64_t>(settings.pale->value())};
        if (NAMEW && label.focused) {
            const int RIM = std::max(1, px(1, label.scale));
            ink(PEN.get(), CHyprColor{sc<uint64_t>(settings.focus->value())});
            cairo_rectangle(PEN.get(), LEFT, TOP - RIM, NAMEW, f.height + 2 * RIM);
            cairo_fill(PEN.get());
        }
        if (NAMEW)
            put(PEN.get(), f, NAME.get(), LEFT + HALF, TOP, height, label.focused ? CHyprColor{sc<uint64_t>(settings.focusText->value())} : DIM);
        if (FITS)
            put(PEN.get(), f, REST.get(), X, TOP, height, label.focused ? PALE : DIM);
        const auto SAYS = [](const Lettering& l, const std::string& text) { return text == pango_layout_get_text(l.get()); };
        return {upload(SURFACE.get()), SAYS(NAME, TAG) && SAYS(REST, TITLE) && (FITS || TITLE.empty())};
    }

    // Signs, one character to a dot. A dot is two pixels, like the letters' strokes.
    static const std::map<eSign, std::array<std::string_view, 6>> SIGNS = {
        {SIGN_MINIMIZE, {"      ", "      ", "      ", "      ", "      ", "######"}},
        {SIGN_MAXIMIZE, {"######", "#    #", "#    #", "#    #", "#    #", "######"}},
        {SIGN_RESTORE, {" #####", " #   #", "#### #", "#  # #", "#  ###", "####  "}},
        {SIGN_CLOSE, {"#    #", " #  # ", "  ##  ", "  ##  ", " #  # ", "#    #"}},
    };

    static std::map<std::tuple<int, int, int, uint32_t>, SP<Render::ITexture>> drawn;

    SP<Render::ITexture> sign(eSign which, int cell, float scale, const CHyprColor& color) {
        const int DOT = std::max(1, px(2, scale));
        if (drawn.size() > 256) // colors and scales that nobody asks for any more
            drawn.clear();
        auto& tex = drawn[{which, cell, DOT, color.getAsHex()}];
        if (tex)
            return tex;

        const Surface SURFACE{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cell, cell)};
        const Pen     PEN{cairo_create(SURFACE.get())};
        const int     AT = (cell - 6 * DOT) / 2;
        cairo_set_antialias(PEN.get(), CAIRO_ANTIALIAS_NONE);
        ink(PEN.get(), color);
        for (int y = AT; const auto ROW : SIGNS.at(which)) {
            for (int x = AT; const char C : ROW) {
                if (C == '#')
                    cairo_rectangle(PEN.get(), x, y, DOT, DOT);
                x += DOT;
            }
            y += DOT;
        }
        cairo_fill(PEN.get());
        return tex = upload(SURFACE.get());
    }

    SP<Render::ITexture> dashes(int length, bool upright, float scale, const CHyprColor& color) {
        if (length < 1)
            return nullptr;
        const int THICK = std::max(1, px(2, scale)), DASH = std::max(2, px(10, scale)), STEP = 2 * DASH;
        const Surface SURFACE{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, upright ? THICK : length, upright ? length : THICK)};
        const Pen     PEN{cairo_create(SURFACE.get())};
        cairo_set_antialias(PEN.get(), CAIRO_ANTIALIAS_NONE);
        // Black between them, or they would be lost over a white window.
        ink(PEN.get(), CHyprColor{sc<uint64_t>(settings.box->value())});
        cairo_paint(PEN.get());
        ink(PEN.get(), color);
        // Both ends begin with a dash, so that the corners are closed.
        const int N = std::max(1, (length - DASH) / STEP);
        for (int i = 0; i <= N; i++) {
            const int AT = sc<int>(std::lround(sc<double>(length - DASH) * i / N));
            cairo_rectangle(PEN.get(), upright ? 0 : AT, upright ? AT : 0, upright ? THICK : DASH, upright ? DASH : THICK);
        }
        cairo_fill(PEN.get());
        return upload(SURFACE.get());
    }

    void forgetLetters() {
        drawn.clear();
        face(1.F) = SFace{};
    }
}
