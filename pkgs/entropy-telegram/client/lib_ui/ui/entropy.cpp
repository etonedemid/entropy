/*
This file is part of Entropy's build of Telegram Desktop (author: etonedemid).
It is under the same license as Telegram Desktop: GPL-3.0-or-later with OpenSSL exception.
*/
#include "ui/entropy.h"

#include "ui/style/style_core_palette.h"
#include "base/basic_types.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QMap>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontMetrics>
#include <QtGui/QPainter>

#include <algorithm>
#include <cmath>

namespace Entropy {
namespace {

enum class Token {
	Box,
	Text,
	Pale,
	Dim,
	Faint,
	Well,
	Focus,
	FocusText,
	Hot,
	HotText,
	Bad,
	Selection,
	Clear,
};

struct Entry {
	const char *name;
	Token token;
	int alpha;
};

constexpr Entry kPalette[] = {
#include "ui/entropy_palette.inc"
};

[[nodiscard]] bool Flag(const char *name) {
	const auto value = qEnvironmentVariable(name);
	return !value.isEmpty() && value != u"0"_q;
}

// The `key = "value"` lines of one section of a TOML file; enough for shell.toml's [hud] and colors.toml.
[[nodiscard]] QMap<QString, QString> Read(const QString &path, const QString &section) {
	auto result = QMap<QString, QString>();
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	auto current = QString();
	while (!file.atEnd()) {
		const auto line = QString::fromUtf8(file.readLine(4096)).trimmed();
		if (line.startsWith('[')) {
			current = line.mid(1, line.indexOf(']') - 1).trimmed();
			continue;
		}
		const auto equals = line.indexOf('=');
		if (current != section || equals <= 0 || line.startsWith('#')) {
			continue;
		}
		auto value = line.mid(equals + 1).trimmed();
		if (value.startsWith('"')) {
			value = value.mid(1, value.indexOf('"', 1) - 1);
		}
		result.insert(line.left(equals).trimmed(), value);
	}
	return result;
}

[[nodiscard]] QColor Mix(const QColor &a, const QColor &b, double share) {
	return QColor(
		int(std::lround(a.red() + (b.red() - a.red()) * share)),
		int(std::lround(a.green() + (b.green() - a.green()) * share)),
		int(std::lround(a.blue() + (b.blue() - a.blue()) * share)));
}

[[nodiscard]] Hud ReadColors() {
	const auto theme = QDir::homePath() + u"/.local/state/omarchy/current/theme/"_q;
	const auto own = Read(theme + u"shell.toml"_q, u"hud"_q);
	const auto base = Read(theme + u"colors.toml"_q, QString());
	const auto pick = [](const QMap<QString, QString> &from, const char *key, const QColor &fallback) {
		const auto value = QColor(from.value(QString::fromLatin1(key)));
		return value.isValid() ? value : fallback;
	};

	// Entropy's values, then what a theme without [hud] says with its palette, then the theme's [hud].
	auto box = QColor(0x04, 0x02, 0x02);
	auto text = QColor(0xff, 0x6a, 0x60);
	auto pale = QColor(0xff, 0xe8, 0xe0);
	auto dim = QColor(0xa8, 0x3c, 0x3a);
	auto faint = QColor(0x5c, 0x1f, 0x22);
	auto well = QColor(0x14, 0x08, 0x09);
	auto hot = QColor(0xe0, 0x14, 0x14);
	auto bad = QColor(0xff, 0x48, 0x48);
	if (own.isEmpty() && !base.isEmpty()) {
		const auto background = pick(base, "background", box.lighter(160));
		box = background.darker(160);
		text = pale = pick(base, "foreground", text);
		hot = pick(base, "accent", hot);
		bad = pick(base, "red", bad);
		dim = Mix(text, box, 0.4);
		faint = Mix(text, box, 0.65);
		well = Mix(box, text, 0.07);
	}
	auto result = Hud();
	result.box = pick(own, "box", box);
	result.text = pick(own, "text", text);
	result.pale = pick(own, "pale", pale);
	result.dim = pick(own, "dim", dim);
	result.faint = pick(own, "faint", faint);
	result.well = pick(own, "well", well);
	result.focus = pick(own, "focus", result.pale);
	result.focusText = pick(own, "focus-text", result.box);
	result.hot = pick(own, "hot", hot);
	result.hotText = pick(own, "hot-text", result.box);
	result.bad = pick(own, "bad", bad);
	result.selection = Mix(result.box, result.hot, 0.24);
	return result;
}

// The same broken pattern every time for the same seed, as qs.Hud draws it.
[[nodiscard]] bool Kept(int i, int seed) {
	auto h = uint32_t((i + 1) ^ (seed * 7919)) * uint32_t(2654435761u);
	h ^= h >> 15;
	return ((h * uint32_t(2246822519u)) % 1000) < 360;
}

} // namespace

bool Active() {
	static const auto result = Flag("ENTROPY_TELEGRAM_LOOK")
		&& !Flag("ENTROPY_PLAIN_CLIENTS");
	return result;
}

const Hud &Colors() {
	static const auto result = ReadColors();
	return result;
}

QString FontFamily() {
	return u"Entropy Mono"_q;
}

int FontSize(int requested) {
	return (requested <= 12)
		? 16
		: (requested < 28)
		? 20
		: (requested < 56)
		? 40
		: 80;
}

const QFont &Mono(int size) {
	static auto cache = QMap<int, QFont>();
	auto i = cache.find(size);
	if (i == cache.end()) {
		auto font = QFont(FontFamily());
		font.setPixelSize(size);
		font.setStyleStrategy(QFont::NoAntialias);
		i = cache.insert(size, font);
	}
	return i.value();
}

void PaintPalette(style::palette &to) {
	const auto &hud = Colors();
	for (const auto &entry : kPalette) {
		auto color = [&] {
			switch (entry.token) {
			case Token::Box: return hud.box;
			case Token::Text: return hud.text;
			case Token::Pale: return hud.pale;
			case Token::Dim: return hud.dim;
			case Token::Faint: return hud.faint;
			case Token::Well: return hud.well;
			case Token::Focus: return hud.focus;
			case Token::FocusText: return hud.focusText;
			case Token::Hot: return hud.hot;
			case Token::HotText: return hud.hotText;
			case Token::Bad: return hud.bad;
			case Token::Selection: return hud.selection;
			case Token::Clear: return QColor(0, 0, 0);
			}
			return hud.text;
		}();
		color.setAlpha((entry.token == Token::Clear) ? 0 : entry.alpha);
		to.setColor(QLatin1String(entry.name), color);
	}
}

void PaintOutline(QPainter &p, const QRect &rect, const QColor &color, int width) {
	p.fillRect(rect.x(), rect.y(), rect.width(), width, color);
	p.fillRect(rect.x(), rect.y() + rect.height() - width, rect.width(), width, color);
	p.fillRect(rect.x(), rect.y() + width, width, rect.height() - 2 * width, color);
	p.fillRect(rect.x() + rect.width() - width, rect.y() + width, width, rect.height() - 2 * width, color);
}

void PaintDashes(QPainter &p, int x, int y, int width, const QColor &color, int seed) {
	constexpr auto kCell = 10;
	for (auto i = 0; i != width / kCell; ++i) {
		if (Kept(i, seed)) {
			p.fillRect(x + i * kCell, y, kCell, 2, color);
		}
	}
}

void PaintLetters(QPainter &p, int x, int y, const QString &text, const QColor &color, int size) {
	const auto &font = Mono(size);
	p.save();
	p.setFont(font);
	p.setPen(color);
	p.drawText(x, y + QFontMetrics(font).ascent(), text);
	p.restore();
}

void PaintMeter(QPainter &p, const QRect &rect, double value, const QColor &full, const QColor &empty) {
	if (rect.width() < 80) {
		// No room for letters beside the sign in the middle: the same meter as blocks along the bottom edge.
		constexpr auto kBlock = 6, kStep = 8;
		const auto cells = std::max((rect.width() + kStep - kBlock) / kStep, 1);
		const auto lit = int(std::lround(std::clamp(value, 0., 1.) * cells));
		const auto x = rect.x() + (rect.width() - cells * kStep + kStep - kBlock) / 2;
		for (auto i = 0; i != cells; ++i) {
			p.fillRect(x + i * kStep, rect.y() + rect.height() - 4, kBlock, 4, (i < lit) ? full : empty);
		}
		return;
	}
	const auto size = 20;
	const auto cell = size / 2;
	const auto cells = std::max(rect.width() / cell - 2, 1);
	const auto share = std::clamp(value, 0., 1.);
	auto filled = int(std::lround(share * cells));
	if (share > 0. && !filled) {
		filled = 1;
	} else if (share < 1. && filled == cells && cells > 1) {
		filled = cells - 1;
	}
	const auto width = (cells + 2) * cell;
	const auto x = rect.x() + (rect.width() - width) / 2;
	const auto y = rect.y() + (rect.height() - size) / 2;
	PaintLetters(p, x, y, u"["_q, full, size);
	PaintLetters(p, x + cell, y, QString(filled, '#'), full, size);
	PaintLetters(p, x + cell * (filled + 1), y, QString(cells - filled, '-'), empty, size);
	PaintLetters(p, x + cell * (cells + 1), y, u"]"_q, full, size);
}

void Sharpen(QImage &mask) {
	const auto format = mask.format();
	if (format != QImage::Format_ARGB32_Premultiplied
		&& format != QImage::Format_ARGB32
		&& format != QImage::Format_RGB32
		&& format != QImage::Format_Grayscale8) {
		mask = mask.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	}
	const auto bytes = mask.width() * (mask.depth() / 8);
	for (auto y = 0; y != mask.height(); ++y) {
		auto line = mask.scanLine(y);
		for (auto x = 0; x != bytes; ++x) {
			line[x] = (line[x] >= 100) ? 255 : 0;
		}
	}
}

} // namespace Entropy
