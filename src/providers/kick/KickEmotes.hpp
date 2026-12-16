#pragma once

#include <array>
#include <utility>

#include <QStringView>

#include "messages/Emote.hpp"

namespace chatterino {

class KickEmotes
{
public:
    static constexpr std::array<std::pair<QStringView, QStringView>, 12>
        collectibles{{
            {u"5747996", u"collectiblesGoldenKEKW"},
            {u"5747999", u"collectiblesGoldenFIRE"},
            {u"5748000", u"collectiblesGoldenKEKLEO"},
            {u"5748002", u"collectiblesGoldenL"},
            {u"5748003", u"collectiblesGoldenLULW"},
            {u"5748007", u"collectiblesGoldenW"},
            {u"5748008", u"collectiblesGoldenLOOT"},
            {u"5748009", u"collectiblesDIESOFCRINGE"},
            {u"5748011", u"collectiblesListening"},
            {u"5748012", u"collectiblesNOWAYING"},
            {u"5748015", u"collectiblesVoices"},
            {u"5748041", u"collectibleswideratJAM"},
        }};

    static EmotePtr emoteForID(QStringView id, QStringView name);
};

}  // namespace chatterino
