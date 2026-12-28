// Author: etonedemid
// The start-up log as a style for Qt programs: flat black, square, a letter of 8 x 16, a control 24 high, marks made of
// characters. The same rules and sizes as files/usr/share/themes/Entropy/gtk-4.0/gtk.css (docs/look.md, docs/programs.md).
//
// The colors come from the palette. A color scheme can name the ones a palette has no place for in a group [Entropy]
// (Hot, Dim, Faint, Well, Pale, Bad); without it they are mixed from the palette, so other themes keep the shapes.
#include <QtWidgets>
#include <cmath>
#include <memory>
#include <span>
#include <utility>

namespace {

struct Ink { QColor box, text, pale, dim, faint, well, focus, onFocus, hot, onHot, bad; } ink;

QColor mix(const QColor &a, const QColor &b, float t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t, a.blueF() + (b.blueF() - a.blueF()) * t);
}

void readInk(const QPalette &p) {
    ink.box = p.color(QPalette::Active, QPalette::Window); ink.text = p.color(QPalette::Active, QPalette::WindowText);
    ink.focus = p.color(QPalette::Active, QPalette::Highlight); ink.onFocus = p.color(QPalette::Active, QPalette::HighlightedText);
    ink.pale = ink.text; ink.dim = mix(ink.box, ink.text, .6f); ink.faint = mix(ink.box, ink.text, .3f); ink.well = mix(ink.box, ink.text, .06f);
    ink.hot = ink.focus; ink.bad = ink.text;
    const QString scheme = qApp ? qApp->property("KDE_COLOR_SCHEME_PATH").toString() : QString();
    QSettings own(scheme.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/state/entropy/current/theme/qtengine.colors") : scheme, QSettings::IniFormat);
    own.beginGroup(QStringLiteral("Entropy"));
    auto take = [&own](const char *key, QColor &c) {
        const QStringList v = own.value(QLatin1String(key)).toStringList(); if (v.size() != 3) return;
        const int red = v[0].toInt(), green = v[1].toInt(), blue = v[2].toInt();
        if (red >= 0 && red < 256 && green >= 0 && green < 256 && blue >= 0 && blue < 256) c = QColor(red, green, blue);
    };
    take("Hot", ink.hot); take("Dim", ink.dim); take("Faint", ink.faint); take("Well", ink.well); take("Pale", ink.pale); take("Bad", ink.bad);
    ink.onHot = ink.onFocus;
}

// ---- drawing on whole pixels
void outline(QPainter *p, const QRect &r, const QColor &c) {
    if (r.width() < 1 || r.height() < 1) return;
    p->fillRect(QRect(r.left(), r.top(), r.width(), 1), c); p->fillRect(QRect(r.left(), r.bottom(), r.width(), 1), c);
    p->fillRect(QRect(r.left(), r.top(), 1, r.height()), c); p->fillRect(QRect(r.right(), r.top(), 1, r.height()), c);
}

enum Way { Down, Left, Up, Right };
void arrow(QPainter *p, const QRect &r, Way way, const QColor &c) {
    // A chevron two pixels thick, 12 x 7, as the letters are drawn.
    const int x = r.x() + (r.width() - 16) / 2, y = r.y() + (r.height() - 16) / 2;
    for (int i = 0; i < 6; ++i) for (int side = 0; side < 2; ++side) {
        const int along = side ? 12 - i : 2 + i, down = 6 + i;                     // pixel pairs, pointing down in a 16 x 16 field
        QRect q(along, down, 2, 1);
        if (way == Up) q = QRect(along, 15 - down, 2, 1);
        if (way == Right) q = QRect(down, along, 1, 2);
        if (way == Left) q = QRect(15 - down, along, 1, 2);
        p->fillRect(q.translated(x, y), c);
    }
}

void plusMinus(QPainter *p, const QRect &r, bool plus, const QColor &c) {
    const int x = r.x() + (r.width() - 10) / 2, y = r.y() + (r.height() - 10) / 2;
    p->fillRect(x, y + 4, 10, 2, c);
    if (plus) p->fillRect(x + 4, y, 2, 10, c);
}

void cross(QPainter *p, const QRect &r, const QColor &c) {
    const int x = r.x() + (r.width() - 8) / 2, y = r.y() + (r.height() - 8) / 2;
    for (int i = 0; i < 7; ++i) { p->fillRect(x + i, y + i, 2, 1, c); p->fillRect(x + 6 - i, y + i, 2, 1, c); }
}

/** The cells of a meter, 6 px on and 2 off; `from` and `to` in pixels along it. */
void cells(QPainter *p, const QRect &r, bool level, int from, int to, const QColor &c) {
    for (int at = 0; at + 6 <= (level ? r.width() : r.height()); at += 8) {
        if (at + 3 < from || at + 3 >= to) continue;
        p->fillRect(level ? QRect(r.x() + at, r.y(), 6, r.height()) : QRect(r.x(), r.bottom() - at - 5, r.width(), 6), c);
    }
}

/** "[x]" with its brackets in one color and what is inside in another, on the line of the words beside it. */
void mark(QPainter *p, const QRect &r, const char *pair, const char *inside, const QColor &c, const QColor &in) {
    const QFontMetrics fm(p->font()); const int cw = fm.horizontalAdvance(QLatin1Char('[')), y = r.y() + (r.height() - fm.height()) / 2 + fm.ascent();
    p->setPen(c); p->drawText(r.x(), y, QString(QLatin1Char(pair[0]))); p->drawText(r.x() + 2 * cw, y, QString(QLatin1Char(pair[1])));
    p->setPen(in); p->drawText(r.x() + cw, y, QLatin1String(inside));
}

const char *inside(QStyle::State s, bool round) { return s & QStyle::State_NoChange ? "-" : s & QStyle::State_On ? (round ? "o" : "x") : " "; }

bool enabled(const QStyleOption *o) { return o->state & QStyle::State_Enabled; }
bool hover(const QStyleOption *o) { return enabled(o) && (o->state & QStyle::State_MouseOver); }
/** Focus shows once the keyboard is in use, as in GTK. */
bool focused(const QStyleOption *o) { return enabled(o) && (o->state & QStyle::State_HasFocus) && (o->state & QStyle::State_KeyboardFocusChange); }

/** How a thing one can press looks now: a pale or red box with black letters, or letters with or without an outline. */
struct Face { QColor fill, line, words; };
Face face(const QStyleOption *o, bool quiet, bool wanted = false) {
    if (!enabled(o)) return { o->state & QStyle::State_On ? ink.faint : QColor(), quiet ? QColor() : ink.faint, ink.dim };
    if (focused(o)) return { ink.focus, ink.focus, ink.onFocus };
    if (o->state & (QStyle::State_On | QStyle::State_Sunken)) return { ink.hot, ink.hot, ink.onHot };
    if (hover(o) || wanted) return { QColor(), ink.pale, ink.pale };
    return { QColor(), quiet ? QColor() : ink.faint, ink.text };
}
void paint(QPainter *p, const QRect &r, const Face &f) {
    if (f.fill.isValid()) p->fillRect(r, f.fill);
    if (f.line.isValid()) outline(p, r, f.line);
}
/** An open list is not "on": the rows below show it. */
Face comboFace(const QStyleOption *o) { return enabled(o) && !focused(o) && (o->state & (QStyle::State_On | QStyle::State_Sunken)) ? Face{ QColor(), ink.pale, ink.pale } : face(o, false); }
/** One line of a picture. Nothing of one that does not have a whole QRgb to a dot. */
std::span<QRgb> dots(QImage &im, int y) {
    return im.depth() == 32 ? std::span(reinterpret_cast<QRgb *>(im.scanLine(y)), size_t(im.width())) : std::span<QRgb>();
}
/** A picture that is off: its lights in the dim color. */
void darken(QImage &im) {
    for (int y = 0; y < im.height(); ++y)
        for (QRgb &light : dots(im, y)) if (qAlpha(light)) { QColor c = mix(ink.box, ink.dim, qMin(1.f, float(qGray(light)) / 140.f)); c.setAlpha(qAlpha(light)); light = c.rgba(); }
}
/** An icon of one color takes the color of the words beside it. A picture keeps its colors, and goes dark when it is off. */
QPixmap tinted(const QIcon &icon, const QSize &size, const QColor &c, bool on, QIcon::State state, const QPainter *p) {
    const qreal dpr = p && p->device() ? p->device()->devicePixelRatio() : 1.;
    const QPixmap pm = icon.pixmap(size, dpr, QIcon::Normal, state); if (pm.isNull()) return pm;
    QImage im = pm.toImage().convertToFormat(QImage::Format_ARGB32); QRgb first = 0; bool one = true;
    for (int y = 0; one && y < im.height(); ++y) for (const QRgb dot : dots(im, y)) if (qAlpha(dot) > 160) {
        if (!first) first = dot;
        one = qMax(qAbs(qRed(first) - qRed(dot)), qMax(qAbs(qGreen(first) - qGreen(dot)), qAbs(qBlue(first) - qBlue(dot)))) < 24;
        if (!one) break;
    }
    if (one) { QPainter q(&im); q.setCompositionMode(QPainter::CompositionMode_SourceIn); q.fillRect(QRect(QPoint(), im.size()), c); }
    else if (!on) darken(im);
    else return pm;
    im.setDevicePixelRatio(dpr); return QPixmap::fromImage(im);
}
void paintIcon(QPainter *p, const QRect &r, const QIcon &icon, const QSize &size, const QColor &c, bool on, QIcon::State state = QIcon::Off) {
    const QPixmap pm = tinted(icon, size, c, on, state, p); const QSize s = pm.deviceIndependentSize().toSize();
    p->drawPixmap(r.x() + (r.width() - s.width()) / 2, r.y() + (r.height() - s.height()) / 2, pm);
}

/** Some programs carry their own colored icon and show it in a tab (Kate). The icon theme's drawing of them goes there. */
QIcon ours(const QIcon &icon) {
    if (icon.isNull() || icon.cacheKey() != QApplication::windowIcon().cacheKey()) return icon;
    for (const QString &name : { QGuiApplication::desktopFileName(), QCoreApplication::applicationName() })
        if (!name.isEmpty() && QIcon::hasThemeIcon(name)) return QIcon::fromTheme(name);
    return icon;
}

/** The sides of a frame that already have a line: at the window's own edge, and under its toolbars. */
void frame(QPainter *p, const QRect &r, const QWidget *w, const QColor &c) {
    const QWidget *top = w ? w->window() : nullptr;
    if (!top || top == w || r != w->rect()) { outline(p, r, c); return; }
    const QRect at(w->mapTo(top, QPoint()), w->size()); const auto main = qobject_cast<const QMainWindow *>(top);
    if (at.top() > (main && main->centralWidget() ? main->centralWidget()->y() : 0)) p->fillRect(r.x(), r.y(), r.width(), 1, c);
    if (at.bottom() < top->rect().bottom()) p->fillRect(r.x(), r.bottom(), r.width(), 1, c);
    if (at.left() > 0) p->fillRect(r.x(), r.y(), 1, r.height(), c);
    if (at.right() < top->rect().right()) p->fillRect(r.right(), r.y(), 1, r.height(), c);
}

bool level(const QStyleOption *o) { return o->state & QStyle::State_Horizontal; }

} // namespace

class EntropyStyle : public QCommonStyle {
    Q_OBJECT
public:
    // ---- once per program and per widget
    void polish(QPalette &p) override {
        readInk(p);
        for (auto role : { QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::PlaceholderText, QPalette::Link }) p.setColor(QPalette::Disabled, role, ink.dim);
        p.setColor(QPalette::Disabled, QPalette::Highlight, ink.faint); p.setColor(QPalette::Disabled, QPalette::HighlightedText, ink.box);
        p.setColor(QPalette::PlaceholderText, ink.dim);
    }
    void polish(QApplication *app) override {
        QCommonStyle::polish(app);
        // What one types is pale.
        QPalette typed = QApplication::palette(); typed.setColor(QPalette::Active, QPalette::Text, ink.pale); typed.setColor(QPalette::Inactive, QPalette::Text, ink.pale);
        for (auto name : { "QLineEdit", "QAbstractSpinBox" }) QApplication::setPalette(typed, name);
    }
    void polish(QWidget *w) override {
        QCommonStyle::polish(w);
        if (qobject_cast<QAbstractButton *>(w) || qobject_cast<QComboBox *>(w) || qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QLineEdit *>(w) || qobject_cast<QAbstractSlider *>(w)
            || qobject_cast<QTabBar *>(w) || qobject_cast<QHeaderView *>(w) || qobject_cast<QGroupBox *>(w) || qobject_cast<QSplitterHandle *>(w)) w->setAttribute(Qt::WA_Hover);
        if (auto view = qobject_cast<QAbstractItemView *>(w)) view->viewport()->setAttribute(Qt::WA_Hover);
        // Gwenview shades a bar with a color between ground and letters. There is one ground.
        if (w->autoFillBackground()) switch (w->backgroundRole()) { case QPalette::Mid: case QPalette::Midlight: case QPalette::Light: case QPalette::Dark: w->setBackgroundRole(QPalette::Window); break; default: break; }
        if (w->inherits("KMessageWidget")) w->installEventFilter(this);
    }
    void unpolish(QWidget *w) override { w->removeEventFilter(this); QCommonStyle::unpolish(w); }

    // KDE's message bar paints itself, round and in four fixed colors that no color scheme reaches. Its words, icon and
    // buttons are widgets of their own, so its paint event is only the ground.
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() != QEvent::Paint || !o->isWidgetType() || !o->inherits("KMessageWidget")) return QCommonStyle::eventFilter(o, e);
        auto w = static_cast<QWidget *>(o); QPainter p(w); const QRect r = w->rect();
        const int kind = o->property("messageType").toInt();                        // Positive, Information, Warning, Error
        const QColor c = kind == 3 ? ink.bad : kind == 2 ? ink.hot : kind == 0 ? ink.pale : ink.dim;
        p.fillRect(r, ink.well); outline(&p, r, ink.faint);
        p.fillRect(w->isRightToLeft() ? QRect(r.right() - 3, r.y(), 4, r.height()) : QRect(r.x(), r.y(), 4, r.height()), c);
        return true;
    }

    // ---- sizes
    int pixelMetric(PixelMetric m, const QStyleOption *o, const QWidget *w) const override {
        switch (m) {
        case PM_DefaultFrameWidth: case PM_SpinBoxFrameWidth: case PM_ComboBoxFrameWidth: case PM_MenuPanelWidth: case PM_TabBarBaseHeight: return 1;
        case PM_ButtonDefaultIndicator: case PM_ButtonShiftHorizontal: case PM_ButtonShiftVertical: case PM_MenuHMargin: case PM_MenuBarPanelWidth: case PM_MenuBarItemSpacing:
        case PM_MenuBarHMargin: case PM_MenuBarVMargin: case PM_ToolBarFrameWidth: case PM_TabBarTabOverlap: case PM_TabBarBaseOverlap: case PM_TabBarTabShiftHorizontal:
        case PM_TabBarTabShiftVertical: case PM_ScrollView_ScrollBarSpacing: case PM_ScrollView_ScrollBarOverlap: case PM_DockWidgetFrameWidth: case PM_SubMenuOverlap: return 0;
        case PM_TextCursorWidth: case PM_ToolTipLabelFrameWidth: case PM_MdiSubWindowFrameWidth: return 2;
        case PM_FocusFrameHMargin: case PM_FocusFrameVMargin: return 3;
        case PM_MenuVMargin: case PM_ToolBarItemMargin: case PM_ToolBarItemSpacing: case PM_HeaderMargin: case PM_HeaderGripMargin: case PM_DockWidgetTitleMargin: case PM_LineEditIconMargin: return 4;
        case PM_SplitterWidth: return qobject_cast<const QSplitter *>(w) ? 5 : 1;      // Dolphin's status bar measures its place with it
        case PM_DockWidgetSeparatorExtent: return 5;
        case PM_ButtonMargin: case PM_ScrollBarExtent: case PM_SliderLength: case PM_ProgressBarChunkWidth: case PM_CheckBoxLabelSpacing: case PM_RadioButtonLabelSpacing: case PM_ToolBarHandleExtent:
        case PM_LayoutLeftMargin: case PM_LayoutTopMargin: case PM_LayoutRightMargin: case PM_LayoutBottomMargin: case PM_LayoutHorizontalSpacing: case PM_LayoutVerticalSpacing: case PM_TabBarTabVSpace: return 8;
        case PM_ToolBarSeparatorExtent: return 9;
        case PM_MenuButtonIndicator: case PM_ButtonIconSize: case PM_SmallIconSize: case PM_ToolBarIconSize: case PM_ListViewIconSize: case PM_TabBarIconSize: case PM_LineEditIconSize: case PM_TitleBarButtonIconSize:
        case PM_IndicatorHeight: case PM_ExclusiveIndicatorHeight: case PM_SliderThickness: case PM_SliderControlThickness: case PM_TabCloseIndicatorWidth: case PM_TabCloseIndicatorHeight: case PM_HeaderMarkSize:
        case PM_TreeViewIndentation: case PM_ToolBarExtensionExtent: case PM_SizeGripSize: case PM_TabBarTabHSpace: return 16;
        case PM_IndicatorWidth: case PM_ExclusiveIndicatorWidth: case PM_TabBarScrollButtonWidth: case PM_HeaderDefaultSectionSizeVertical: case PM_TitleBarHeight: return 24;
        case PM_ScrollBarSliderMin: case PM_LargeIconSize: case PM_IconViewIconSize: case PM_MessageBoxIconSize: return 32;
        default: return QCommonStyle::pixelMetric(m, o, w);
        }
    }

    QSize sizeFromContents(ContentsType t, const QStyleOption *o, const QSize &s, const QWidget *w) const override {
        switch (t) {
        case CT_PushButton: {
            const auto b = qstyleoption_cast<const QStyleOptionButton *>(o);
            return { qMax(s.width() + 16, b && b->text.isEmpty() ? 24 : 64), qMax(s.height() + 6, 24) };
        }
        case CT_ToolButton: {
            const auto b = qstyleoption_cast<const QStyleOptionToolButton *>(o);
            const bool words = b && !b->text.isEmpty() && b->toolButtonStyle != Qt::ToolButtonIconOnly;
            const bool arrowBeside = b && words && (b->features & QStyleOptionToolButton::HasMenu) && !(b->features & QStyleOptionToolButton::MenuButtonPopup);
            return { s.width() + (words ? 4 : 8) + (arrowBeside ? 16 : 0), qMax(s.height() + 6, 24) };
        }
        case CT_LineEdit: {                                                        // inside a spin box or a combo box it has no frame, and no size of its own
            const auto f = qstyleoption_cast<const QStyleOptionFrame *>(o); return f && f->lineWidth > 0 ? QSize(s.width() + 12, qMax(s.height() + 2, 24)) : QSize(s.width() + 10, s.height());
        }
        case CT_ComboBox: return { s.width() + 40, qMax(s.height() + 6, 24) };
        case CT_SpinBox: return { s.width() + 48 + 8, qMax(s.height() + 2, 24) };
        case CT_CheckBox: case CT_RadioButton: return { s.width() + (qstyleoption_cast<const QStyleOptionButton *>(o) && !static_cast<const QStyleOptionButton *>(o)->text.isEmpty() ? 32 : 24), qMax(s.height() + 6, 24) };
        case CT_MenuBarItem: return { s.width() + 16, 24 };
        case CT_ItemViewItem: { QSize r = QCommonStyle::sizeFromContents(t, o, s, w); return { r.width() + 2, qMax(r.height() + 4, 24) }; }
        case CT_HeaderSection: { QSize r = QCommonStyle::sizeFromContents(t, o, s, w); return { r.width() + 8, qMax(r.height(), 24) }; }
        case CT_TabBarTab: return { s.width(), qMax(s.height(), 24) };
        case CT_ProgressBar: return { qMax(s.width(), 160), qMax(s.height(), 24) };
        case CT_MenuItem: {
            const auto i = qstyleoption_cast<const QStyleOptionMenuItem *>(o); if (!i) break;
            if (i->menuItemType == QStyleOptionMenuItem::Separator && i->text.isEmpty()) return { 16, 9 };
            int width = s.width() + 32 + (i->menuHasCheckableItems ? 32 : 0) + (i->maxIconWidth && !i->icon.isNull() ? 24 : 0);
            if (i->text.contains(QLatin1Char('\t'))) width += 32;
            if (i->menuItemType == QStyleOptionMenuItem::SubMenu) width += 24;
            return { qMax(width, 128), 24 };
        }
        default: break;
        }
        return QCommonStyle::sizeFromContents(t, o, s, w);
    }

    QRect subElementRect(SubElement e, const QStyleOption *o, const QWidget *w) const override {
        const QRect r = o->rect;
        auto at = [&](QRect q) { return visualRect(o->direction, r, q); };
        switch (e) {
        case SE_CheckBoxIndicator: case SE_RadioButtonIndicator: return at({ r.x(), r.y() + (r.height() - 16) / 2, 24, 16 });
        case SE_CheckBoxContents: case SE_RadioButtonContents: return at(r.adjusted(32, 0, 0, 0));
        case SE_CheckBoxFocusRect: case SE_RadioButtonFocusRect: case SE_CheckBoxClickRect: case SE_RadioButtonClickRect: case SE_PushButtonFocusRect: return r;
        case SE_LineEditContents: return r.adjusted(5, 1, -5, -1);
        case SE_ProgressBarGroove: case SE_ProgressBarContents: case SE_ProgressBarLabel: {
            const auto b = qstyleoption_cast<const QStyleOptionProgressBar *>(o);
            const int words = b && b->textVisible && level(o) && b->maximum > b->minimum ? qMax(b->fontMetrics.horizontalAdvance(QStringLiteral("100%")), b->fontMetrics.horizontalAdvance(b->text)) + 8 : 0;
            return at(e == SE_ProgressBarLabel ? QRect(r.right() - words + 1, r.y(), words, r.height()) : r.adjusted(0, 0, -words, 0));
        }
        case SE_HeaderLabel: return r.adjusted(4, 0, -4 - (headerSorted(o) ? 16 : 0), 0);
        case SE_HeaderArrow: return at({ r.right() - 19, r.y() + (r.height() - 16) / 2, 16, 16 });
        case SE_TabWidgetLeftCorner: case SE_TabWidgetRightCorner: default: return QCommonStyle::subElementRect(e, o, w);
        }
    }
    static bool headerSorted(const QStyleOption *o) {
        const auto h = qstyleoption_cast<const QStyleOptionHeader *>(o); return h && h->sortIndicator != QStyleOptionHeader::None;
    }

    QRect subControlRect(ComplexControl cc, const QStyleOptionComplex *o, SubControl sc, const QWidget *w) const override {
        const QRect r = o->rect;
        auto at = [&](QRect q) { return visualRect(o->direction, r, q); };
        switch (cc) {
        case CC_SpinBox:
            if (const auto s = qstyleoption_cast<const QStyleOptionSpinBox *>(o)) {
                const int side = s->buttonSymbols == QAbstractSpinBox::NoButtons ? 0 : 24;
                if (sc == SC_SpinBoxDown) return at({ r.right() + 1 - 2 * side, r.y(), side, r.height() });
                if (sc == SC_SpinBoxUp) return at({ r.right() + 1 - side, r.y(), side, r.height() });
                if (sc == SC_SpinBoxEditField) return at(r.adjusted(1, 1, -1 - 2 * side, -1));
                return r;
            }
            break;
        case CC_ComboBox:
            if (sc == SC_ComboBoxArrow) return at({ r.right() - 23, r.y(), 24, r.height() });
            if (sc == SC_ComboBoxEditField) { const auto c = qstyleoption_cast<const QStyleOptionComboBox *>(o); return at(r.adjusted(c && c->editable ? 1 : 8, 1, -24, -1)); }
            return r;
        case CC_ScrollBar:
            if (const auto s = qstyleoption_cast<const QStyleOptionSlider *>(o)) {
                const bool flat = s->orientation == Qt::Horizontal; const int len = flat ? r.width() : r.height();
                int size = len; const qint64 range = qint64(s->maximum) - s->minimum, page = qMax(0, s->pageStep);
                if (range > 0) size = qBound(qMin(32, len), int(page * len / (range + page)), len);
                const int pos = sliderPositionFromValue(s->minimum, s->maximum, s->sliderPosition, len - size, s->upsideDown);
                auto part = [&](int a, int n) { return at(flat ? QRect(r.x() + a, r.y(), n, r.height()) : QRect(r.x(), r.y() + a, r.width(), n)); };
                switch (sc) {
                case SC_ScrollBarSlider: return part(pos, size);
                case SC_ScrollBarSubPage: return part(0, pos);
                case SC_ScrollBarAddPage: return part(pos + size, len - pos - size);
                case SC_ScrollBarGroove: return r;
                default: return {};
                }
            }
            break;
        case CC_GroupBox:
            if (const auto g = qstyleoption_cast<const QStyleOptionGroupBox *>(o)) {
                const bool check = g->subControls & SC_GroupBoxCheckBox; const int head = g->text.isEmpty() && !check ? 0 : 24, lead = check ? 32 : 16;
                if (sc == SC_GroupBoxCheckBox) return at({ r.x(), r.y() + 4, 24, 16 });
                if (sc == SC_GroupBoxLabel) return at({ r.x() + lead, r.y(), qMin(g->fontMetrics.horizontalAdvance(g->text) + 8, r.width() - lead), head });
                if (sc == SC_GroupBoxFrame) return r;
                return r.adjusted(0, head, 0, 0);
            }
            break;
        case CC_ToolButton:
            if (const auto b = qstyleoption_cast<const QStyleOptionToolButton *>(o)) {
                const int side = b->features & QStyleOptionToolButton::MenuButtonPopup ? 16 : 0;
                return at(sc == SC_ToolButtonMenu ? QRect(r.right() + 1 - side, r.y(), side, r.height()) : r.adjusted(0, 0, -side, 0));
            }
            break;
        default: break;
        }
        return QCommonStyle::subControlRect(cc, o, sc, w);
    }

    int styleHint(StyleHint h, const QStyleOption *o, const QWidget *w, QStyleHintReturn *ret) const override {
        switch (h) {
        case SH_Widget_Animate: case SH_Widget_Animation_Duration: case SH_EtchDisabledText: case SH_DitherDisabledText: case SH_ComboBox_Popup: case SH_ScrollBar_Transient: case SH_UnderlineShortcut:
        case SH_DialogButtonBox_ButtonsHaveIcons: case SH_ToolBox_SelectedPageTitleBold: case SH_Menu_FlashTriggeredItem: case SH_Menu_FadeOutOnHide: case SH_ItemView_PaintAlternatingRowColorsForEmptyArea:
        case SH_SpinBox_AnimateButton: case SH_DrawMenuBarSeparator: return 0;
        case SH_ItemView_ShowDecorationSelected: case SH_ItemView_ArrowKeysNavigateIntoChildren: case SH_Menu_MouseTracking: case SH_MenuBar_MouseTracking: case SH_ComboBox_ListMouseTracking: case SH_Menu_Scrollable:
        case SH_Menu_SloppySubMenus: case SH_ScrollBar_LeftClickAbsolutePosition: case SH_ScrollBar_MiddleClickAbsolutePosition: case SH_TitleBar_NoBorder: case SH_Menu_SupportsSections: return 1;
        case SH_ToolTipLabel_Opacity: return 255;
        case SH_LineEdit_PasswordCharacter: return '*';
        case SH_Table_GridLineColor: return int(ink.faint.rgba());
        case SH_GroupBox_TextLabelColor: return int(ink.pale.rgba());
        case SH_Header_ArrowAlignment: return Qt::AlignRight | Qt::AlignVCenter;
        case SH_FormLayoutLabelAlignment: return Qt::AlignLeft | Qt::AlignVCenter;
        case SH_Slider_AbsoluteSetButtons: return Qt::LeftButton | Qt::MiddleButton;
        case SH_Slider_PageSetButtons: return 0;
        default: return QCommonStyle::styleHint(h, o, w, ret);
        }
    }

    /** Icons that are off go dark, and a selected one keeps its picture. */
    QPixmap generatedIconPixmap(QIcon::Mode mode, const QPixmap &pm, const QStyleOption *o) const override {
        if (mode != QIcon::Disabled) return pm;
        QImage im = pm.toImage().convertToFormat(QImage::Format_ARGB32); darken(im);
        Q_UNUSED(o); QPixmap out = QPixmap::fromImage(im); out.setDevicePixelRatio(pm.devicePixelRatio()); return out;
    }

    /** Signs that Qt would draw in black. */
    QIcon standardIcon(StandardPixmap s, const QStyleOption *o, const QWidget *w) const override {
        QPixmap pm(16, 16); pm.fill(Qt::transparent); QPainter p(&pm); const QRect r = pm.rect();
        switch (s) {
        case SP_ToolBarHorizontalExtensionButton: arrow(&p, r, Right, ink.text); break;
        case SP_ToolBarVerticalExtensionButton: arrow(&p, r, Down, ink.text); break;
        case SP_DockWidgetCloseButton: case SP_TitleBarCloseButton: cross(&p, r, ink.text); break;
        case SP_TitleBarNormalButton: for (int i = 0; i < 2; ++i) outline(&p, r.adjusted(3 + i, 3 + i, -3 - i, -3 - i), ink.text); break;
        default: p.end(); return QCommonStyle::standardIcon(s, o, w);
        }
        p.end(); return QIcon(pm);
    }

    // ---- the simple parts
    void drawPrimitive(PrimitiveElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const override {
        const QRect r = o->rect;
        switch (e) {
        case PE_FrameDefaultButton: case PE_FrameStatusBarItem: case PE_FrameDockWidget: case PE_PanelStatusBar: case PE_PanelToolBar: case PE_FrameGroupBox: case PE_IndicatorTabTear: case PE_IndicatorTabTearRight: return;
        case PE_PanelMenuBar: return;
        case PE_FrameFocusRect: outline(p, r, ink.pale); return;
        case PE_Frame: frame(p, r, w, ink.faint); return;
        case PE_FrameButtonBevel: case PE_FrameButtonTool: outline(p, r, ink.faint); return;
        case PE_FrameMenu: case PE_FrameWindow: outline(p, r, ink.dim); return;
        case PE_PanelMenu: p->fillRect(r, ink.box); return;
        case PE_PanelScrollAreaCorner: p->fillRect(r, ink.box); return;
        case PE_PanelTipLabel: p->fillRect(r, ink.focus); return;
        case PE_FrameLineEdit: outline(p, r, enabled(o) && (o->state & State_HasFocus) ? ink.pale : ink.faint); return;
        case PE_PanelLineEdit:
            if (const auto f = qstyleoption_cast<const QStyleOptionFrame *>(o)) {
                if (f->lineWidth > 0) { p->fillRect(r, enabled(o) ? ink.well : ink.box); proxy()->drawPrimitive(PE_FrameLineEdit, o, p, w); }
                else if (w && !qobject_cast<QAbstractSpinBox *>(w->parentWidget()) && !qobject_cast<QComboBox *>(w->parentWidget())) p->fillRect(r, o->palette.brush(QPalette::Base));
            }
            return;
        case PE_FrameTabWidget: {
            const auto f = qstyleoption_cast<const QStyleOptionTabWidgetFrame *>(o); const auto s = f ? f->shape : QTabBar::RoundedNorth;
            if (s == QTabBar::RoundedSouth || s == QTabBar::TriangularSouth) p->fillRect(r.x(), r.bottom(), r.width(), 1, ink.faint);
            else if (s == QTabBar::RoundedWest || s == QTabBar::TriangularWest) p->fillRect(r.x(), r.y(), 1, r.height(), ink.faint);
            else if (s == QTabBar::RoundedEast || s == QTabBar::TriangularEast) p->fillRect(r.right(), r.y(), 1, r.height(), ink.faint);
            else p->fillRect(r.x(), r.y(), r.width(), 1, ink.faint);
            return;
        }
        case PE_FrameTabBarBase: {
            const auto f = qstyleoption_cast<const QStyleOptionTabBarBase *>(o); const auto s = f ? f->shape : QTabBar::RoundedNorth;
            if (s == QTabBar::RoundedSouth || s == QTabBar::TriangularSouth) p->fillRect(r.x(), r.y(), r.width(), 1, ink.faint);
            else if (s == QTabBar::RoundedWest || s == QTabBar::TriangularWest) p->fillRect(r.right(), r.y(), 1, r.height(), ink.faint);
            else if (s == QTabBar::RoundedEast || s == QTabBar::TriangularEast) p->fillRect(r.x(), r.y(), 1, r.height(), ink.faint);
            else p->fillRect(r.x(), r.bottom(), r.width(), 1, ink.faint);
            return;
        }
        case PE_PanelButtonCommand: case PE_PanelButtonBevel: {
            const auto b = qstyleoption_cast<const QStyleOptionButton *>(o);
            paint(p, r, face(o, b && (b->features & QStyleOptionButton::Flat), b && (b->features & QStyleOptionButton::DefaultButton))); return;
        }
        case PE_PanelButtonTool: paint(p, r, face(o, o->state & State_AutoRaise)); return;
        case PE_IndicatorButtonDropDown: arrow(p, r, Down, ink.text); return;
        case PE_PanelItemViewItem: case PE_PanelItemViewRow: {
            const auto v = qstyleoption_cast<const QStyleOptionViewItem *>(o);
            if (o->state & State_Selected) {
                if (e == PE_PanelItemViewItem || (v && v->showDecorationSelected)) p->fillRect(r, enabled(o) ? ink.focus : ink.faint);
                // KDE's list of places writes the chosen row in the ordinary color of its own copy of this option, after we painted.
                if (v && v->widget && v->widget->inherits("KFilePlacesView")) for (auto role : { QPalette::Text, QPalette::WindowText }) const_cast<QStyleOptionViewItem *>(v)->palette.setColor(role, ink.onFocus);
                return;
            }
            if (v && v->backgroundBrush.style() != Qt::NoBrush && e == PE_PanelItemViewItem) p->fillRect(r, v->backgroundBrush);
            if (hover(o) && e == PE_PanelItemViewItem) {                              // one box around a row of several columns
                const auto at = v ? v->viewItemPosition : QStyleOptionViewItem::Invalid; const bool rtl = o->direction == Qt::RightToLeft;
                const bool first = at != QStyleOptionViewItem::Middle && at != (rtl ? QStyleOptionViewItem::Beginning : QStyleOptionViewItem::End), last = at != QStyleOptionViewItem::Middle && at != (rtl ? QStyleOptionViewItem::End : QStyleOptionViewItem::Beginning);
                p->save(); p->setClipRect(r, Qt::IntersectClip); outline(p, r.adjusted(first ? 0 : -2, 0, last ? 0 : 2, 0), ink.pale); p->restore();
            }
            return;
        }
        case PE_IndicatorItemViewItemDrop: r.height() == 0 ? p->fillRect(r.x(), r.y(), r.width(), 2, ink.pale) : outline(p, r, ink.pale); return;
        case PE_IndicatorArrowDown: case PE_IndicatorSpinDown: arrow(p, r, Down, words(o)); return;
        case PE_IndicatorArrowUp: case PE_IndicatorSpinUp: arrow(p, r, Up, words(o)); return;
        case PE_IndicatorArrowLeft: arrow(p, r, Left, words(o)); return;
        case PE_IndicatorArrowRight: case PE_IndicatorColumnViewArrow: arrow(p, r, Right, words(o)); return;
        case PE_IndicatorSpinPlus: plusMinus(p, r, true, words(o)); return;
        case PE_IndicatorSpinMinus: plusMinus(p, r, false, words(o)); return;
        case PE_IndicatorHeaderArrow:
            if (const auto h = qstyleoption_cast<const QStyleOptionHeader *>(o)) arrow(p, r, h->sortIndicator == QStyleOptionHeader::SortUp ? Up : Down, ink.pale);
            return;
        case PE_IndicatorBranch:
            if (o->state & State_Children) arrow(p, r, o->state & State_Open ? Down : o->direction == Qt::RightToLeft ? Left : Right, o->state & State_Selected ? ink.onFocus : hover(o) ? ink.pale : ink.text);
            return;
        case PE_IndicatorCheckBox: case PE_IndicatorItemViewItemCheck: case PE_IndicatorMenuCheckMark: case PE_IndicatorRadioButton: {
            const bool round = e == PE_IndicatorRadioButton, lit = (e == PE_IndicatorItemViewItemCheck && (o->state & State_Selected)) || focused(o);
            const QColor c = !enabled(o) ? ink.dim : lit ? ink.onFocus : ink.text;
            p->save(); if (e == PE_IndicatorItemViewItemCheck) p->setFont(QApplication::font());
            mark(p, r, round ? "()" : "[]", inside(o->state, round), c, !enabled(o) ? ink.dim : lit ? ink.onFocus : ink.pale); p->restore(); return;
        }
        case PE_IndicatorTabClose: cross(p, r, o->state & State_Selected ? ink.onHot : hover(o) ? ink.pale : ink.dim); return;
        case PE_IndicatorToolBarSeparator: level(o) ? p->fillRect(r.x() + r.width() / 2, r.y() + 4, 1, r.height() - 8, ink.faint) : p->fillRect(r.x() + 4, r.y() + r.height() / 2, r.width() - 8, 1, ink.faint); return;
        case PE_IndicatorToolBarHandle: level(o) ? cells(p, QRect(r.x() + 3, r.y() + 4, 2, r.height() - 8), false, 0, 4096, ink.faint) : cells(p, QRect(r.x() + 4, r.y() + 3, r.width() - 8, 2), true, 0, 4096, ink.faint); return;
        case PE_IndicatorDockWidgetResizeHandle: level(o) ? p->fillRect(r.x(), r.y() + r.height() / 2, r.width(), 1, hover(o) ? ink.pale : ink.faint) : p->fillRect(r.x() + r.width() / 2, r.y(), 1, r.height(), hover(o) ? ink.pale : ink.faint); return;
        case PE_IndicatorProgressChunk: cells(p, r, true, 0, r.width(), ink.pale); return;
        default: QCommonStyle::drawPrimitive(e, o, p, w);
        }
    }
    static QColor words(const QStyleOption *o) {
        if (!enabled(o)) return ink.dim;
        const QColor c = o->palette.color(QPalette::ButtonText); return c == ink.onFocus || (o->state & State_Selected) ? ink.onFocus : hover(o) ? ink.pale : ink.text;
    }

    // ---- controls
    void drawControl(ControlElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const override {
        const QRect r = o->rect;
        switch (e) {
        case CE_PushButtonBevel:
            if (const auto b = qstyleoption_cast<const QStyleOptionButton *>(o)) {
                proxy()->drawPrimitive(PE_PanelButtonCommand, o, p, w);
                if (b->features & QStyleOptionButton::HasMenu) arrow(p, visualRect(o->direction, r, { r.right() - 23, r.y(), 16, r.height() }), Down, face(o, false).words);
                return;
            }
            break;
        case CE_PushButtonLabel:
            if (const auto b = qstyleoption_cast<const QStyleOptionButton *>(o)) {
                QStyleOptionButton l = *b; const Face f = face(o, false, b->features & QStyleOptionButton::DefaultButton);
                l.palette.setColor(QPalette::ButtonText, f.words); l.state &= ~State_HasFocus;
                if (!b->icon.isNull()) { l.icon = QIcon(tinted(b->icon, b->iconSize, f.words, enabled(o), o->state & State_On ? QIcon::On : QIcon::Off, p)); l.icon.addPixmap(l.icon.pixmap(b->iconSize), QIcon::Disabled); }
                QCommonStyle::drawControl(e, &l, p, w); return;
            }
            break;
        case CE_CheckBox: case CE_RadioButton:
            if (const auto b = qstyleoption_cast<const QStyleOptionButton *>(o)) {
                const bool round = e == CE_RadioButton, lit = focused(o);
                QStyleOptionButton part = *b; part.rect = proxy()->subElementRect(round ? SE_RadioButtonIndicator : SE_CheckBoxIndicator, o, w);
                const QRect all = proxy()->subElementRect(round ? SE_RadioButtonContents : SE_CheckBoxContents, o, w);
                const int long_ = b->text.isEmpty() ? 28 : 40 + b->fontMetrics.size(Qt::TextShowMnemonic, b->text).width() + (b->icon.isNull() ? 0 : b->iconSize.width() + 4);
                if (lit) p->fillRect(visualRect(o->direction, r, { r.x(), r.y() + (r.height() - 24) / 2, qMin(r.width(), long_), 24 }), ink.focus);
                p->save(); p->setFont(w ? w->font() : p->font());
                proxy()->drawPrimitive(round ? PE_IndicatorRadioButton : PE_IndicatorCheckBox, &part, p, w);
                p->restore();
                part.rect = all; const QColor c = !enabled(o) ? ink.dim : lit ? ink.onFocus : hover(o) ? ink.pale : ink.text;
                QRect t = all;
                if (!b->icon.isNull()) { paintIcon(p, visualRect(o->direction, all, { all.x(), all.y(), b->iconSize.width(), all.height() }), b->icon, b->iconSize, c, enabled(o)); t = visualRect(o->direction, all, all.adjusted(b->iconSize.width() + 4, 0, 0, 0)); }
                p->setPen(c); p->drawText(t, int(visualAlignment(o->direction, Qt::AlignLeft | Qt::AlignVCenter)) | Qt::TextHideMnemonic | Qt::TextWordWrap, b->text);
                return;
            }
            break;
        case CE_ComboBoxLabel:
            if (const auto c = qstyleoption_cast<const QStyleOptionComboBox *>(o)) {
                if (c->editable) return;
                const Face f = comboFace(o); QRect t = proxy()->subControlRect(CC_ComboBox, c, SC_ComboBoxEditField, w);
                if (!c->currentIcon.isNull()) { paintIcon(p, visualRect(o->direction, t, { t.x(), t.y(), c->iconSize.width(), t.height() }), c->currentIcon, c->iconSize, f.words, enabled(o)); t = visualRect(o->direction, t, t.adjusted(c->iconSize.width() + 8, 0, 0, 0)); }
                p->setPen(f.words); p->drawText(t, int(visualAlignment(o->direction, Qt::AlignLeft | Qt::AlignVCenter)), c->fontMetrics.elidedText(c->currentText, Qt::ElideRight, t.width()));
                return;
            }
            break;
        case CE_ToolButtonLabel:
            if (const auto b = qstyleoption_cast<const QStyleOptionToolButton *>(o)) {
                const Face f = face(o, o->state & State_AutoRaise);
                if (b->features & QStyleOptionToolButton::Arrow && b->arrowType != Qt::NoArrow) { arrow(p, r, b->arrowType == Qt::UpArrow ? Up : b->arrowType == Qt::LeftArrow ? Left : b->arrowType == Qt::RightArrow ? Right : Down, f.words); return; }
                const bool pic = !b->icon.isNull() && b->toolButtonStyle != Qt::ToolButtonTextOnly, says = !b->text.isEmpty() && (b->toolButtonStyle != Qt::ToolButtonIconOnly || !pic);
                const auto state = o->state & State_On ? QIcon::On : QIcon::Off; p->setPen(f.words); p->setFont(b->font);
                if (!says) { if (pic) paintIcon(p, r, b->icon, b->iconSize, f.words, enabled(o), state); return; }
                if (pic && b->toolButtonStyle == Qt::ToolButtonTextUnderIcon) {
                    const int line = b->fontMetrics.height(); paintIcon(p, r.adjusted(0, 3, 0, -line - 3), b->icon, b->iconSize, f.words, enabled(o), state);
                    p->drawText(r.adjusted(0, r.height() - line - 3, 0, -3), Qt::AlignCenter | Qt::TextHideMnemonic, b->text); return;
                }
                const int lead = pic ? b->iconSize.width() + 8 : 0, words = b->fontMetrics.size(Qt::TextHideMnemonic, b->text).width(), x = qMax(4, (r.width() - lead - words) / 2);
                if (pic) paintIcon(p, visualRect(o->direction, r, { r.x() + x, r.y(), b->iconSize.width(), r.height() }), b->icon, b->iconSize, f.words, enabled(o), state);
                p->drawText(visualRect(o->direction, r, { r.x() + x + lead, r.y(), qMax(words, r.width() - x - lead), r.height() }), int(visualAlignment(o->direction, Qt::AlignLeft | Qt::AlignVCenter)) | Qt::TextHideMnemonic, b->text); return;
            }
            break;
        case CE_MenuBarEmptyArea: case CE_MenuEmptyArea: case CE_MenuHMargin: case CE_MenuVMargin: p->fillRect(r, ink.box); return;
        case CE_MenuBarItem:
            if (const auto i = qstyleoption_cast<const QStyleOptionMenuItem *>(o)) {
                const bool lit = enabled(o) && (o->state & (State_Selected | State_Sunken));
                p->fillRect(r, lit ? ink.focus : ink.box); p->setPen(!enabled(o) ? ink.dim : lit ? ink.onFocus : ink.text);
                p->drawText(r, Qt::AlignCenter | Qt::TextHideMnemonic | Qt::TextSingleLine, i->text); return;
            }
            break;
        case CE_MenuScroller: p->fillRect(r, ink.box); arrow(p, r, o->state & State_DownArrow ? Down : Up, ink.text); return;
        case CE_MenuTearoff: return;
        case CE_MenuItem:
            if (const auto i = qstyleoption_cast<const QStyleOptionMenuItem *>(o)) { menuItem(i, p); return; }
            break;
        case CE_ProgressBarGroove: cells(p, r.adjusted(0, level(o) ? (r.height() - 8) / 2 : 0, 0, level(o) ? -((r.height() - 8) / 2) : 0), level(o), 0, 1 << 20, ink.faint); return;
        case CE_ProgressBarContents:
            if (const auto b = qstyleoption_cast<const QStyleOptionProgressBar *>(o)) {
                const bool flat = level(o); const QRect g = flat ? QRect(r.x(), r.y() + (r.height() - 8) / 2, r.width(), 8) : QRect(r.x() + (r.width() - 8) / 2, r.y(), 8, r.height()); const int len = flat ? g.width() : g.height();
                if (b->maximum <= b->minimum) {                                    // nobody knows how long: three cells walk to and fro, only while painted
                    const int n = qMax(1, len / 8 - 2), step = int(QDateTime::currentMSecsSinceEpoch() / 120 % (2 * n)), at = 8 * (step < n ? step : 2 * n - step - 1);
                    cells(p, g, flat, at, at + 24, ink.pale);
                    if (w && !walkers.contains(w)) walkers.append(const_cast<QWidget *>(w));
                    if (w && !walk.isActive()) walk.start(120, const_cast<EntropyStyle *>(this));
                } else cells(p, g, flat, 0, int(len * (double(b->progress) - b->minimum) / (double(b->maximum) - b->minimum) + .5), enabled(o) ? ink.pale : ink.dim);
                return;
            }
            break;
        case CE_ProgressBarLabel:
            if (const auto b = qstyleoption_cast<const QStyleOptionProgressBar *>(o)) {
                if (b->maximum <= b->minimum || !level(o)) return;
                p->setPen(enabled(o) ? ink.pale : ink.dim); p->drawText(r, Qt::AlignRight | Qt::AlignVCenter, b->text); return;
            }
            break;
        case CE_HeaderSection: p->fillRect(r, ink.box); p->fillRect(r.x(), r.bottom(), r.width(), 1, ink.faint); if (hover(o)) outline(p, r, ink.pale); return;
        case CE_HeaderEmptyArea: p->fillRect(r, ink.box); p->fillRect(r.x(), r.bottom(), r.width(), 1, ink.faint); return;
        case CE_HeaderLabel:
            if (const auto h = qstyleoption_cast<const QStyleOptionHeader *>(o)) {
                QStyleOptionHeaderV2 l; if (const auto v2 = qstyleoption_cast<const QStyleOptionHeaderV2 *>(o)) l = *v2; else static_cast<QStyleOptionHeader &>(l) = *h;
                l.palette.setColor(QPalette::ButtonText, hover(o) ? ink.pale : ink.dim); l.state &= ~State_On; const QFont was = p->font(); QFont plain = was; plain.setBold(false); p->setFont(plain);
                const int along = int(l.textAlignment) & Qt::AlignHorizontal_Mask;       // up and down always in the middle: Dolphin's own header does not say
                if (l.icon.isNull()) { p->setPen(hover(o) ? ink.pale : ink.dim); p->drawText(r, (along ? along : int(Qt::AlignLeft)) | Qt::AlignVCenter | Qt::TextSingleLine, l.fontMetrics.elidedText(l.text, Qt::ElideRight, r.width())); }
                else QCommonStyle::drawControl(e, &l, p, w);
                p->setFont(was); return;
            }
            break;
        case CE_TabBarTabShape:
            if (const auto t = qstyleoption_cast<const QStyleOptionTab *>(o)) { const bool on = o->state & State_Selected; if (on) p->fillRect(r, focused(o) ? ink.focus : ink.hot); else if (hover(o)) outline(p, r, ink.pale); Q_UNUSED(t); return; }
            break;
        case CE_TabBarTabLabel:
            if (const auto t = qstyleoption_cast<const QStyleOptionTab *>(o)) {
                QStyleOptionTab l = *t; const bool on = o->state & State_Selected;
                l.palette.setColor(QPalette::WindowText, on ? ink.onHot : !enabled(o) ? ink.dim : hover(o) ? ink.pale : ink.text); if (!t->icon.isNull()) l.icon = QIcon(tinted(ours(t->icon), t->iconSize.isValid() ? t->iconSize : QSize(16, 16), l.palette.color(QPalette::WindowText), enabled(o), QIcon::Off, p));
                l.state &= ~State_HasFocus; QCommonStyle::drawControl(e, &l, p, w); return;
            }
            break;
        case CE_ToolBar:
            if (const auto t = qstyleoption_cast<const QStyleOptionToolBar *>(o)) {
                p->fillRect(r, ink.box); const bool last = t->positionOfLine == QStyleOptionToolBar::End || t->positionOfLine == QStyleOptionToolBar::OnlyOne;
                if (t->toolBarArea == Qt::TopToolBarArea && last) p->fillRect(r.x(), r.bottom(), r.width(), 1, ink.faint);
                if (t->toolBarArea == Qt::BottomToolBarArea) p->fillRect(r.x(), r.y(), r.width(), 1, ink.faint);
                return;
            }
            break;
        case CE_Splitter: level(o) ? p->fillRect(r.x() + r.width() / 2, r.y(), 1, r.height(), hover(o) ? ink.pale : ink.faint) : p->fillRect(r.x(), r.y() + r.height() / 2, r.width(), 1, hover(o) ? ink.pale : ink.faint); return;
        case CE_RubberBand: outline(p, r, ink.pale); return;
        case CE_SizeGrip: return;
        case CE_DockWidgetTitle:
            if (const auto d = qstyleoption_cast<const QStyleOptionDockWidget *>(o)) {
                const QRect t = proxy()->subElementRect(SE_DockWidgetTitleBarText, o, w); p->setPen(ink.pale);
                p->drawText(t.adjusted(4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextHideMnemonic, QStringLiteral("$ ") + d->fontMetrics.elidedText(d->title, Qt::ElideRight, t.width() - 20)); return;
            }
            break;
        case CE_ToolBoxTabShape: p->fillRect(r.x(), r.bottom(), r.width(), 1, ink.faint); if (hover(o)) outline(p, r, ink.pale); return;
        case CE_ToolBoxTabLabel:
            if (const auto t = qstyleoption_cast<const QStyleOptionToolBox *>(o)) { arrow(p, { r.x() + 4, r.y(), 16, r.height() }, o->state & State_Selected ? Down : Right, ink.text); p->setPen(o->state & State_Selected ? ink.pale : ink.text); p->drawText(r.adjusted(24, 0, -4, 0), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextHideMnemonic, t->text); return; }
            break;
        case CE_ShapedFrame:
            if (const auto f = qstyleoption_cast<const QStyleOptionFrame *>(o)) {
                const bool line = f->frameShape == QFrame::HLine || f->frameShape == QFrame::VLine;
                if (f->frameShape == QFrame::HLine) p->fillRect(r.x(), r.y() + r.height() / 2, r.width(), 1, ink.faint);
                else if (f->frameShape == QFrame::VLine) p->fillRect(r.x() + r.width() / 2, r.y(), 1, r.height(), ink.faint);
                if (line || f->frameShape == QFrame::NoFrame) return;
                outline(p, r, ink.faint); return;
            }
            break;
        default: break;
        }
        QCommonStyle::drawControl(e, o, p, w);
    }

    static void menuItem(const QStyleOptionMenuItem *i, QPainter *p) {
        const QRect r = i->rect; const bool on = enabled(i), lit = on && (i->state & State_Selected), left = i->direction != Qt::RightToLeft;
        auto at = [&](int x, int width) { return visualRect(i->direction, r, { r.x() + x, r.y(), width, r.height() }); };
        const QColor c = !on ? ink.dim : lit ? ink.onFocus : ink.text;
        p->fillRect(r, lit ? ink.focus : ink.box); p->setFont(i->font);
        if (i->menuItemType == QStyleOptionMenuItem::Separator) {
            if (i->text.isEmpty()) p->fillRect(r.x() + 8, r.y() + r.height() / 2, r.width() - 16, 1, ink.faint);
            else { p->setPen(ink.pale); p->drawText(at(16, r.width() - 24), int(left ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter | Qt::TextHideMnemonic, QStringLiteral("$ ") + i->text); }
            return;
        }
        if (lit) { p->setPen(c); p->drawText(at(4, 12), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral(">")); }
        int x = 16;
        if (i->menuHasCheckableItems) {
            if (i->checkType != QStyleOptionMenuItem::NotCheckable) {
                const bool round = i->checkType == QStyleOptionMenuItem::Exclusive;
                mark(p, at(x, 24), round ? "()" : "[]", i->checked ? (round ? "o" : "x") : " ", c, !on ? ink.dim : lit ? ink.onFocus : ink.pale);
            }
            x += 32;
        }
        if (i->maxIconWidth && !i->icon.isNull()) { paintIcon(p, at(x, 16), i->icon, { 16, 16 }, c, on); x += 24; }
        const qsizetype tab = i->text.indexOf(QLatin1Char('\t')); const int right = i->menuItemType == QStyleOptionMenuItem::SubMenu ? 24 : 16;
        p->setPen(c); p->drawText(at(x, r.width() - x - right), int(left ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignVCenter | Qt::TextHideMnemonic | Qt::TextSingleLine, tab < 0 ? i->text : i->text.left(tab));
        if (tab >= 0) { p->setPen(lit ? c : ink.dim); p->drawText(at(x, r.width() - x - right), int(left ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter | Qt::TextSingleLine, i->text.mid(tab + 1)); }
        if (i->menuItemType == QStyleOptionMenuItem::SubMenu) arrow(p, at(r.width() - 20, 16), left ? Right : Left, c);
    }

    // ---- controls with parts
    void drawComplexControl(ComplexControl cc, const QStyleOptionComplex *o, QPainter *p, const QWidget *w) const override {
        const QRect r = o->rect;
        switch (cc) {
        case CC_ComboBox:
            if (const auto c = qstyleoption_cast<const QStyleOptionComboBox *>(o)) {
                const QRect a = proxy()->subControlRect(cc, o, SC_ComboBoxArrow, w); Face f = face(o, !c->frame);
                if (c->editable) {
                    p->fillRect(r, enabled(o) ? ink.well : ink.box); f = { QColor(), !enabled(o) ? ink.faint : o->state & State_HasFocus ? ink.pale : ink.faint, hover(o) ? ink.pale : enabled(o) ? ink.text : ink.dim };
                    if (c->frame) { outline(p, r, f.line); p->fillRect(a.x(), a.y() + 1, 1, a.height() - 2, ink.faint); }
                } else {
                    f = comboFace(o); if (!c->frame && !f.fill.isValid() && !hover(o)) f.line = QColor();
                    paint(p, r, f);
                }
                arrow(p, a, Down, f.words); return;
            }
            break;
        case CC_SpinBox:
            if (const auto s = qstyleoption_cast<const QStyleOptionSpinBox *>(o)) {
                p->fillRect(r, enabled(o) ? ink.well : ink.box);
                if (s->buttonSymbols != QAbstractSpinBox::NoButtons) for (auto part : { SC_SpinBoxDown, SC_SpinBoxUp }) {
                    const QRect q = proxy()->subControlRect(cc, o, part, w); const bool can = enabled(o) && (s->stepEnabled & (part == SC_SpinBoxUp ? QAbstractSpinBox::StepUpEnabled : QAbstractSpinBox::StepDownEnabled));
                    const bool here = can && (s->activeSubControls & part), down = here && (o->state & State_Sunken);
                    p->fillRect(q.x(), q.y() + 1, 1, q.height() - 2, ink.faint); if (down) p->fillRect(q, ink.hot);
                    plusMinus(p, q, part == SC_SpinBoxUp, !can ? ink.dim : down ? ink.onHot : here ? ink.pale : ink.text);
                }
                if (s->frame) outline(p, r, enabled(o) && (o->state & State_HasFocus) ? ink.pale : ink.faint);
                return;
            }
            break;
        case CC_ScrollBar:
            if (const auto s = qstyleoption_cast<const QStyleOptionSlider *>(o)) {
                p->fillRect(r, ink.box); if (s->maximum <= s->minimum) return;
                const bool here = enabled(o) && (s->activeSubControls & SC_ScrollBarSlider);
                p->fillRect(proxy()->subControlRect(cc, o, SC_ScrollBarSlider, w).adjusted(2, 2, -2, -2), here && (o->state & State_Sunken) ? ink.pale : here ? ink.text : ink.dim); return;
            }
            break;
        case CC_Slider:
            if (const auto s = qstyleoption_cast<const QStyleOptionSlider *>(o)) {
                const bool flat = s->orientation == Qt::Horizontal; const QRect g = proxy()->subControlRect(cc, o, SC_SliderGroove, w), h = proxy()->subControlRect(cc, o, SC_SliderHandle, w);
                const QRect line = flat ? QRect(g.x(), h.center().y() - 3, g.width(), 8) : QRect(h.center().x() - 3, g.y(), 8, g.height());
                const QColor c = !enabled(o) ? ink.dim : hover(o) ? ink.bad : ink.pale;
                const int len = flat ? line.width() : line.height(), knob = flat ? h.center().x() - g.x() : g.bottom() - h.center().y(); const bool back = flat && s->upsideDown;
                cells(p, line, flat, 0, len, ink.faint); back ? cells(p, line, flat, knob, len, c) : cells(p, line, flat, 0, knob, c);
                p->fillRect(flat ? QRect(h.center().x() - 3, line.y() - 4, 8, 16) : QRect(line.x() - 4, h.center().y() - 3, 16, 8), c);
                if (s->subControls & SC_SliderTickmarks) { QStyleOptionSlider t = *s; t.subControls = SC_SliderTickmarks; t.palette.setColor(QPalette::WindowText, ink.dim); QCommonStyle::drawComplexControl(cc, &t, p, w); }
                if (focused(o)) outline(p, r, ink.pale);
                return;
            }
            break;
        case CC_ToolButton:
            if (const auto b = qstyleoption_cast<const QStyleOptionToolButton *>(o)) {
                const QRect main = proxy()->subControlRect(cc, o, SC_ToolButton, w), side = proxy()->subControlRect(cc, o, SC_ToolButtonMenu, w);
                const bool split = b->features & QStyleOptionToolButton::MenuButtonPopup, menu = (b->features & QStyleOptionToolButton::HasMenu) && !split, words = !b->text.isEmpty() && b->toolButtonStyle != Qt::ToolButtonIconOnly;
                QStyleOptionToolButton l = *b; l.state &= ~(State_Sunken | State_On); if (b->state & State_On || (b->state & State_Sunken && b->activeSubControls & SC_ToolButton)) l.state |= State_Sunken;
                const Face f = face(&l, o->state & State_AutoRaise);
                paint(p, split ? r : main, f.fill.isValid() && split ? Face{ QColor(), ink.hot, f.words } : f); if (split && f.fill.isValid()) p->fillRect(main, f.fill);
                l.rect = visualRect(o->direction, main, main.adjusted(0, 0, words && menu ? -16 : 0, 0)); proxy()->drawControl(CE_ToolButtonLabel, &l, p, w);
                if (split) { const bool open = b->state & State_Sunken && b->activeSubControls & SC_ToolButtonMenu; if (open) p->fillRect(side, ink.hot); arrow(p, side, Down, open ? ink.onHot : f.fill.isValid() ? ink.text : f.words); }
                else if (menu && words) arrow(p, visualRect(o->direction, r, { r.right() - 17, r.y(), 16, r.height() }), Down, f.words);
                return;
            }
            break;
        case CC_GroupBox:
            if (const auto g = qstyleoption_cast<const QStyleOptionGroupBox *>(o)) {
                const QRect t = proxy()->subControlRect(cc, o, SC_GroupBoxLabel, w); p->save(); if (w) p->setFont(w->font());
                if (g->subControls & SC_GroupBoxCheckBox) mark(p, proxy()->subControlRect(cc, o, SC_GroupBoxCheckBox, w), "[]", inside(o->state, false), enabled(o) ? ink.text : ink.dim, ink.pale);
                else if (!g->text.isEmpty()) { p->setPen(ink.pale); p->drawText(QRect(r.x(), r.y(), 16, 24), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("$")); }
                p->setPen(!enabled(o) ? ink.dim : ink.pale); p->drawText(t, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextHideMnemonic, g->text); p->restore(); return;
            }
            break;
        case CC_Dial:
            if (const auto d = qstyleoption_cast<const QStyleOptionSlider *>(o)) {
                const int side = qMin(r.width(), r.height()) - 2; const QRect q(r.x() + (r.width() - side) / 2, r.y() + (r.height() - side) / 2, side, side);
                const double part = d->maximum > d->minimum ? (double(d->sliderPosition) - d->minimum) / (double(d->maximum) - d->minimum) : 0., way = (d->dialWrapping ? 1.5 - 2 * part : 1.25 - 1.5 * part) * M_PI;
                outline(p, q, focused(o) || hover(o) ? ink.pale : ink.faint);
                for (int i = side / 6; i < side / 2 - 3; i += 8) p->fillRect(q.center().x() - 2 + int(i * std::cos(way)), q.center().y() - 2 - int(i * std::sin(way)), 6, 6, enabled(o) ? ink.pale : ink.dim);
                return;
            }
            break;
        case CC_TitleBar:
            if (const auto t = qstyleoption_cast<const QStyleOptionTitleBar *>(o)) {
                p->fillRect(r, ink.box); const bool on = t->titleBarState & State_Active; const QRect label = proxy()->subControlRect(cc, o, SC_TitleBarLabel, w);
                const QString s = t->fontMetrics.elidedText(t->text, Qt::ElideRight, label.width() - 8); if (on) p->fillRect(label.x(), label.y() + 4, t->fontMetrics.horizontalAdvance(s) + 8, 16, ink.hot);
                p->setPen(on ? ink.onHot : ink.dim); p->drawText(label.adjusted(4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, s);
                if (t->subControls & SC_TitleBarCloseButton) cross(p, proxy()->subControlRect(cc, o, SC_TitleBarCloseButton, w), ink.text);
                return;
            }
            break;
        default: break;
        }
        QCommonStyle::drawComplexControl(cc, o, p, w);
    }

protected:
    /** One step of every bar that walked since the last one. Each is painted, and so walks on, or is gone or out of sight. */
    void timerEvent(QTimerEvent *e) override {
        if (e->timerId() != walk.timerId()) { QCommonStyle::timerEvent(e); return; }
        walk.stop(); for (const auto &w : std::exchange(walkers, {})) if (w) w->update();
    }

private:
    // One timer for all bars. A timer for each time one is painted would leave one more behind whenever the program paints it too.
    mutable QBasicTimer walk; mutable QList<QPointer<QWidget>> walkers;
};

class EntropyStylePlugin : public QStylePlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QStyleFactoryInterface_iid FILE "entropy.json")
public:
    QStyle *create(const QString &key) override { return key.compare(QLatin1String("entropy"), Qt::CaseInsensitive) ? nullptr : std::make_unique<EntropyStyle>().release(); }
};

#include "entropystyle.moc"
