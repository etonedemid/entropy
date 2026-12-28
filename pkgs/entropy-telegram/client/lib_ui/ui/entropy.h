/*
This file is part of Entropy's build of Telegram Desktop (author: etonedemid).
It is under the same license as Telegram Desktop: GPL-3.0-or-later with OpenSSL exception.

The look of the desktop's start-up log: one pixel font, flat black, red letters, square corners, a pale box for what is
chosen. It holds only when Active(): the launcher asks for it in Entropy's own session. Otherwise nothing changes.
*/
#pragma once

#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QFont>
#include <QtGui/QImage>

class QPainter;
class QRect;

namespace style {
class palette;
} // namespace style

namespace Entropy {

[[nodiscard]] bool Active();

// The [hud] colors of the theme, read once at start, with Entropy's own as the fallback.
struct Hud {
	QColor box;
	QColor text;
	QColor pale;
	QColor dim;
	QColor faint;
	QColor well;
	QColor focus;
	QColor focusText;
	QColor hot;
	QColor hotText;
	QColor bad;
	QColor selection;
};
[[nodiscard]] const Hud &Colors();

// Entropy Mono has drawings for 16, 20, 40 and 80 px: every size Telegram asks for becomes one of these.
[[nodiscard]] QString FontFamily();
[[nodiscard]] int FontSize(int requested);
[[nodiscard]] const QFont &Mono(int size = 20);

void PaintPalette(style::palette &to);

void PaintOutline(QPainter &p, const QRect &rect, const QColor &color, int width = 1);
void PaintDashes(QPainter &p, int x, int y, int width, const QColor &color, int seed = 1);
// One line of letters, its top left corner at (x, y).
void PaintLetters(QPainter &p, int x, int y, const QString &text, const QColor &color, int size = 20);
// [####----] across the rectangle, as many cells as fit.
void PaintMeter(QPainter &p, const QRect &rect, double value, const QColor &full, const QColor &empty);

// An icon mask with hard edges: every pixel is there or is not.
void Sharpen(QImage &mask);

} // namespace Entropy
