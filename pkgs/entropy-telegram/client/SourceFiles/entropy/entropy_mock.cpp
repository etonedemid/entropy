/*
This file is part of Entropy's build of Telegram Desktop (author: etonedemid).
It is under the same license as Telegram Desktop: GPL-3.0-or-later with OpenSSL exception.

Invented people and invented words, shown in the program's own widgets, so that the look can be checked and pictured.
No server is asked: the session is made up, and it is only ever made in a throw-away working folder under /tmp.
*/
#include "entropy/entropy_mock.h"

#include "base/unixtime.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/notify/data_notify_settings.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_helpers.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "settings.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QDir>
#include <QtCore/QTimer>

namespace Entropy {
namespace {

struct Line {
	int who; // 0 is oneself
	const char *text;
};

constexpr auto kSelf = 900000;

void Fill(not_null<Main::Session*> session) {
	auto &data = session->data();
	const auto now = base::unixtime::now();

	const auto person = [&](int id, const char *first, const char *last) {
		const auto user = data.user(UserId(id));
		user->setName(QString::fromUtf8(first), QString::fromUtf8(last), QString(), QString());
		user->setLoadedStatus(PeerData::LoadedStatus::Normal);
		return user;
	};
	const auto mira = person(901, "Mira", "Okafor");
	const auto jonas = person(902, "Jonas", "Weil");
	const auto lena = person(903, "Lena", "");
	const auto bot = person(904, "Build", "Bot");
	const auto dad = person(905, "Dad", "");
	const auto group = data.chat(ChatId(77));
	group->setName(u"Night shift"_q);
	group->setLoadedStatus(PeerData::LoadedStatus::Normal);

	auto minutes = 600;
	const auto write = [&](not_null<PeerData*> peer, std::initializer_list<Line> lines, int unread) {
		const auto history = data.history(peer);
		history->clearFolder();
		history->addOlderSlice(QVector<MTPMessage>());
		auto last = MsgId();
		for (const auto &line : lines) {
			const auto from = !line.who
				? session->userPeerId()
				: peerFromUser(UserId(line.who));
			const auto item = history->addNewLocalMessage({
				.id = data.nextLocalMessageId(),
				.flags = (MessageFlag::HasFromId
					| (line.who ? MessageFlag() : MessageFlag::Outgoing)),
				.from = from,
				.date = TimeId(now - (minutes--) * 60),
			}, TextWithEntities{ QString::fromUtf8(line.text) }, MTP_messageMediaEmpty());
			last = item->id;
		}
		history->setInboxReadTill(last);
		history->outboxRead(last);
		history->setUnreadCount(unread);
		using Flag = MTPDpeerNotifySettings::Flag;
		data.notifySettings().apply(peer, MTP_peerNotifySettings(
			MTP_flags(Flag::f_mute_until),
			MTPBool(),
			MTPBool(),
			MTP_int(peer->id == lena->id ? std::numeric_limits<int>::max() : 0),
			MTPNotificationSound(),
			MTPNotificationSound(),
			MTPNotificationSound(),
			MTPBool(),
			MTPBool(),
			MTPNotificationSound(),
			MTPNotificationSound(),
			MTPNotificationSound()));
		history->updateChatListSortPosition();
		return history;
	};

	write(dad, {
		{ 905, "Did the printer ever come back?" },
		{ 0, "It did. It only wanted paper." },
	}, 0);
	write(bot, {
		{ 904, "Build 214 passed. 0 warnings, 3 packages, 12 minutes." },
	}, 0);
	write(lena, {
		{ 903, "The photos from Saturday are on the shared drive." },
		{ 903, "Take the ones you like." },
	}, 2);
	write(jonas, {
		{ 902, "Are you still up?" },
		{ 0, "Yes. The long test is running." },
		{ 902, "Then tell me when it is green." },
	}, 1);
	const auto room = write(group, {
		{ 902, "The server room is warm again." },
		{ 903, "Fan two stopped. I ordered a new one, it comes on Friday." },
		{ 0, "I can swap it after lunch." },
		{ 901, "Thank you. The spare screws are in the blue box." },
		{ 901, "Also: somebody left the window open." },
	}, 12);
	// A file, a voice message and an answer to someone, in the group.
	const auto add = [&](int who, DocumentData *document, const char *text, FullReplyTo reply) {
		const auto history = data.history(group);
		auto fields = HistoryItemCommonFields{
			.id = data.nextLocalMessageId(),
			.flags = (MessageFlag::HasFromId
				| (reply.messageId ? MessageFlag::HasReplyInfo : MessageFlag())
				| (who ? MessageFlag() : MessageFlag::Outgoing)),
			.from = who ? peerFromUser(UserId(who)) : session->userPeerId(),
			.replyTo = reply,
			.date = TimeId(now - (minutes--) * 60),
		};
		const auto item = document
			? history->addNewLocalMessage(std::move(fields), document, TextWithEntities{ QString::fromUtf8(text) })
			: history->addNewLocalMessage(std::move(fields), TextWithEntities{ QString::fromUtf8(text) }, MTP_messageMediaEmpty());
		history->setInboxReadTill(item->id);
		return item;
	};
	const auto file = [&](int id, const char *mime, int size, const QVector<MTPDocumentAttribute> &attributes) {
		return data.processDocument(MTP_document(
			MTP_flags(0),
			MTP_long(id),
			MTP_long(0),
			MTP_bytes(),
			MTP_int(now),
			MTP_string(mime),
			MTP_long(size),
			MTP_vector<MTPPhotoSize>(),
			MTPVector<MTPVideoSize>(),
			MTP_int(2),
			MTP_vector<MTPDocumentAttribute>(attributes)));
	};
	auto wave = QByteArray(63, 0);
	for (auto i = 0; i != wave.size(); ++i) {
		wave[i] = char((i * 37 + 11) % 251);
	}
	using Audio = MTPDdocumentAttributeAudio::Flag;
	const auto question = add(902, nullptr, "Did anyone keep the log of last night?", FullReplyTo());
	add(903, file(5001, "text/plain", 48 * 1024, { MTP_documentAttributeFilename(MTP_string("night-shift.log")) }),
		"", FullReplyTo{ .messageId = FullMsgId(group->id, question->id) });
	add(901, file(5002, "audio/ogg", 60 * 1024, { MTP_documentAttributeAudio(
		MTP_flags(Audio::f_voice | Audio::f_waveform),
		MTP_int(14),
		MTPstring(),
		MTPstring(),
		MTP_bytes(wave)) }), "", FullReplyTo());
	add(0, nullptr, "Got it, thank you.", FullReplyTo());

	const auto open = write(mira, {
		{ 901, "Morning. Did you see the new start-up screen?" },
		{ 0, "I did. Red letters on black, line by line." },
		{ 901, "I want every program to look like that." },
		{ 0, "Then every program gets square corners and one font." },
		{ 901, "Even the chat?" },
		{ 0, "Even the chat. You are looking at it." },
		{ 901, "Send me the link when the build is done: https://example.org/entropy" },
		{ 0, "Will do." },
	}, 0);

	data.contactsLoaded() = true;
	data.chatsListDone(nullptr);
	data.chatsListChanged(nullptr);

	if (const auto window = Core::App().activePrimaryWindow()) {
		if (const auto controller = window->sessionController()) {
			const auto which = qEnvironmentVariable("ENTROPY_TELEGRAM_MOCK");
			// The info column counts shared files by the server's message numbers, which invented ones lack.
			Core::App().settings().setThirdSectionInfoEnabled(false);
			if (which == u"group"_q) {
				room->setUnreadCount(0); // or the view waits for the server's unread messages
				controller->showPeerHistory(room->peer->id);
			} else if (which == u"settings"_q) {
				controller->showSettings();
			} else if (which != u"list"_q) {
				controller->showPeerHistory(open->peer->id);
			}
		}
	}
}

} // namespace

void StartMockIfAsked() {
	if (qEnvironmentVariableIsEmpty("ENTROPY_TELEGRAM_MOCK")
		|| !QDir::cleanPath(cWorkingDir()).startsWith(u"/tmp/"_q)) {
		return;
	}
	QTimer::singleShot(1500, [] {
		auto &account = Core::App().activeAccount();
		if (account.sessionExists()) {
			return;
		}
		account.createSession(MTP_user(
			MTP_flags(MTPDuser::Flag::f_self | MTPDuser::Flag::f_first_name),
			MTP_long(kSelf),
			MTPlong(), // access_hash
			MTP_string("Sam"), // first_name
			MTPstring(), // last_name
			MTPstring(), // username
			MTPstring(), // phone
			MTPUserProfilePhoto(),
			MTPUserStatus(),
			MTPint(), // bot_info_version
			MTPVector<MTPRestrictionReason>(),
			MTPstring(), // bot_inline_placeholder
			MTPstring(), // lang_code
			MTPEmojiStatus(),
			MTPVector<MTPUsername>(),
			MTPRecentStory(),
			MTPPeerColor(), // color
			MTPPeerColor(), // profile_color
			MTPint(), // bot_active_users
			MTPlong(), // bot_verification_icon
			MTPlong(), // send_paid_messages_stars
			MTPlong())); // linked_community_id
		QTimer::singleShot(1500, [] {
			auto &account = Core::App().activeAccount();
			if (account.sessionExists()) {
				Fill(&account.session());
			}
		});
	});
}

} // namespace Entropy
