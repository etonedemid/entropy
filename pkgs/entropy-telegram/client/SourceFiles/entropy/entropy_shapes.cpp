/*
This file is part of Entropy's build of Telegram Desktop (author: etonedemid).
It is under the same license as Telegram Desktop: GPL-3.0-or-later with OpenSSL exception.

Square corners everywhere. Telegram rounds things in hundreds of places, so the four calls of Qt that draw a round thing
are taken over at link time (-Wl,--wrap) for the calls this program makes; Qt's own drawing is left alone. Nothing
changes when the look is off.
*/
#include "ui/entropy.h"

#include <QtCore/QRectF>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#define ROUNDED_RECT _ZN8QPainter15drawRoundedRectERK6QRectFddN2Qt8SizeModeE
#define ELLIPSE_F _ZN8QPainter11drawEllipseERK6QRectF
#define ELLIPSE_I _ZN8QPainter11drawEllipseERK5QRect
#define PATH_ROUNDED_RECT _ZN12QPainterPath14addRoundedRectERK6QRectFddN2Qt8SizeModeE
#define PATH_ELLIPSE _ZN12QPainterPath10addEllipseERK6QRectF
#define RENDER_HINT _ZN8QPainter13setRenderHintENS_10RenderHintEb
#define RENDER_HINTS _ZN8QPainter14setRenderHintsE6QFlagsINS_10RenderHintEEb

#define JOIN_(a, b) a##b
#define JOIN(a, b) JOIN_(a, b)
#define WRAP(name) JOIN(__wrap_, name)
#define REAL(name) JOIN(__real_, name)

extern "C" {

void REAL(ROUNDED_RECT)(QPainter *, const QRectF &, qreal, qreal, Qt::SizeMode);
void REAL(ELLIPSE_F)(QPainter *, const QRectF &);
void REAL(ELLIPSE_I)(QPainter *, const QRect &);
void REAL(PATH_ROUNDED_RECT)(QPainterPath *, const QRectF &, qreal, qreal, Qt::SizeMode);
void REAL(PATH_ELLIPSE)(QPainterPath *, const QRectF &);
void REAL(RENDER_HINT)(QPainter *, QPainter::RenderHint, bool);
void REAL(RENDER_HINTS)(QPainter *, QPainter::RenderHints, bool);

void WRAP(ROUNDED_RECT)(QPainter *p, const QRectF &rect, qreal x, qreal y, Qt::SizeMode mode) {
	if (Entropy::Active()) {
		p->drawRect(rect);
	} else {
		REAL(ROUNDED_RECT)(p, rect, x, y, mode);
	}
}

void WRAP(ELLIPSE_F)(QPainter *p, const QRectF &rect) {
	if (Entropy::Active()) {
		p->drawRect(rect);
	} else {
		REAL(ELLIPSE_F)(p, rect);
	}
}

void WRAP(ELLIPSE_I)(QPainter *p, const QRect &rect) {
	if (Entropy::Active()) {
		p->drawRect(rect);
	} else {
		REAL(ELLIPSE_I)(p, rect);
	}
}

void WRAP(PATH_ROUNDED_RECT)(QPainterPath *path, const QRectF &rect, qreal x, qreal y, Qt::SizeMode mode) {
	if (Entropy::Active()) {
		path->addRect(rect);
	} else {
		REAL(PATH_ROUNDED_RECT)(path, rect, x, y, mode);
	}
}

void WRAP(PATH_ELLIPSE)(QPainterPath *path, const QRectF &rect) {
	if (Entropy::Active()) {
		path->addRect(rect);
	} else {
		REAL(PATH_ELLIPSE)(path, rect);
	}
}

void WRAP(RENDER_HINT)(QPainter *p, QPainter::RenderHint hint, bool on) {
	REAL(RENDER_HINT)(p, hint, on && !(hint == QPainter::Antialiasing && Entropy::Active()));
}

void WRAP(RENDER_HINTS)(QPainter *p, QPainter::RenderHints hints, bool on) {
	if (on && Entropy::Active()) {
		hints &= ~QPainter::RenderHints(QPainter::Antialiasing);
	}
	REAL(RENDER_HINTS)(p, hints, on);
}

} // extern "C"
