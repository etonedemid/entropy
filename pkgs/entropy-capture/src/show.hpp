// Author: etonedemid
// The standing picture over every screen, and the hands that pick on it.
#pragma once
#include "paint.hpp"
#include "picker.hpp"
#include "picture.hpp"

namespace capture {

// Where a choice lies on this screen, in its pixels.
Box pixels_on(const Screen &screen, const Choice &choice);
// The picture of a choice: from one screen as it is, or put together from several.
Picture picture_of(const std::list<Screen> &screens, const Choice &choice);

class Show {
public:
    Show(Desk &on, Mode what) : desk(on), mode(what), colors(look()) {}
    Show(const Show &) = delete;
    Show &operator=(const Show &) = delete;
    ~Show();

    // Asks for the surfaces, still empty: they cost nothing while the picture is taken, and are not in it.
    void prepare();
    // Shows it and lets the person pick. CONTROL: a socket where the scripts' names call. Nothing when it was cancelled.
    entropy::Result<std::optional<Choice>> pick(Picker &picker, const entropy::Fd &control);
    // The screens are as they were.
    void close();
    // Only the picture stays, for as long as TIME or until somebody presses Escape.
    void hold(const entropy::Deadline &time);
private:
    struct Page {                       // something to paint on, twice: the compositor reads the other one
        Memory memory;
        Object buffer = 0;
        bool busy = false;
        std::optional<Scene> scene;
        Box lens;
    };
    struct Layer {
        Screen &screen;
        Object base = 0, role = 0, base_view = 0, picture = 0, over = 0, sub = 0, over_view = 0;
        int width = 0, height = 0;      // what the compositor gave it
        std::uint32_t serial = 0;
        Object frame = 0;               // tells when the last one was shown; none: we may draw
        bool shown = false, closed = false, stale = true;
        std::array<Page, 2> pages;
        std::optional<Scene> last;      // what the screen has
        Box last_lens;
        Shot changed;                   // the picture in another format, where it needs one
        explicit Layer(Screen &on) : screen(on) {}
    };
    Desk &desk;
    Mode mode;
    Look colors;
    std::list<Layer> layers;
    Picker *picker = nullptr;
    Picker::End ended = Picker::End::no;
    Object seat = 0, pointer = 0, keyboard = 0, touch = 0, cursor = 0;
    Keymap keymap;
    std::uint32_t modifiers = 0;
    Object under = 0;                   // the surface that has the pointer
    std::optional<std::int32_t> finger;

    void hear_seat();
    void layer(Screen &screen);
    void drop(Layer &layer);
    entropy::Result<> put_up(Layer &layer);
    void configured(Layer &layer);
    void draw(Layer &layer);
    void draw_all();
    Box draw_lens(Canvas &canvas, const Layer &layer);
    void moved(Object surface, Fixed x, Fixed y);
    void button(std::uint32_t code, bool down);
    void did(Picker::End what) { if (ended == Picker::End::no) ended = what; }
    void heard(std::string_view word);
    [[nodiscard]] std::string size_of(const Choice &choice) const;
};

}
