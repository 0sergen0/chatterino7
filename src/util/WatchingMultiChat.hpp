#pragma once

#include <QString>

namespace chatterino {

class Split;

void checkWatchingMultiChat(Split *split);
void acceptWatchingMultiChat(Split *split, const QString &offer);

}  // namespace chatterino
