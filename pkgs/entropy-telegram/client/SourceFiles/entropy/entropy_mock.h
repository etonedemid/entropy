/*
This file is part of Entropy's build of Telegram Desktop (author: etonedemid).
It is under the same license as Telegram Desktop: GPL-3.0-or-later with OpenSSL exception.
*/
#pragma once

namespace Entropy {

// For pictures of the chat list and of messages without an account. It does nothing unless ENTROPY_TELEGRAM_MOCK is set,
// the working folder lies under /tmp and nobody is signed in there. Run it without a network.
void StartMockIfAsked();

} // namespace Entropy
