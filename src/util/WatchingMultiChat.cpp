#include "util/WatchingMultiChat.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "providers/kick/KickApi.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "util/MultiChannel.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/splits/Split.hpp"

#include <QHash>
#include <QPointer>
#include <QStringList>

#include <array>
#include <functional>
#include <tuple>

namespace chatterino {
namespace {

using namespace Qt::Literals;
using Platform = MultiChannel::Platform;

struct LiveSession {
    bool live = false;
    QString id;
};

struct Broadcasts {
    QString twitchId;
    QString kickStart;

    bool complete() const
    {
        return !this->twitchId.isEmpty() && !this->kickStart.isEmpty();
    }

    bool operator==(const Broadcasts &) const = default;
};

struct AcceptedBroadcast {
    Broadcasts broadcasts;
    Platform sendingPlatform;
};

// Remember only broadcasts explicitly accepted during this application run.
// A name alone is insufficient: either platform can start a different stream.
QHash<QString, AcceptedBroadcast> acceptedBroadcasts;

struct WatchingView {
    QPointer<Split> split;
    std::weak_ptr<Channel> proxy;
    QString name;
    Platform platform;

    bool current() const
    {
        const auto viewChannel = this->proxy.lock();
        return this->split && viewChannel &&
               this->split->getIndirectChannel().getType() ==
                   Channel::Type::TwitchWatching &&
               this->split->getChannelView().channel() == viewChannel &&
               this->split->getChannelView().underlyingChannel() ==
                   this->split->getChannel();
    }
};

Platform otherPlatform(Platform platform)
{
    return platform == Platform::Kick ? Platform::Twitch : Platform::Kick;
}

void lookupLiveSession(Platform platform, const QString &name,
                       std::function<void(LiveSession)> callback)
{
    if (platform == Platform::Twitch)
    {
        getHelix()->getStreamByName(
            name,
            [callback, name](bool live, const HelixStream &stream) {
                const bool matches =
                    live &&
                    stream.userLogin.compare(name, Qt::CaseInsensitive) == 0;
                callback({matches, matches ? stream.id : QString()});
            },
            [callback] {
                callback({});
            },
            [] {});
    }
    else
    {
        getKickApi()->getChannelByName(
            name, [callback, name](const ExpectedStr<KickChannelInfo> &result) {
                if (!result || !result->stream.isLive ||
                    result->slug.compare(name, Qt::CaseInsensitive) != 0)
                {
                    callback({});
                    return;
                }

                // Kick's API supplies the start time rather than a stream ID.
                const auto &start = result->stream.startTime;
                callback({true, start.isValid()
                                    ? QString::number(start.toMSecsSinceEpoch())
                                    : QString()});
            });
    }
}

void openMultiChat(const QString &name, Platform platform,
                   const Broadcasts &broadcasts)
{
    const std::array<MultiChannel::Spec, 2> channels{{
        {platform, name},
        {otherPlatform(platform), name},
    }};
    auto multi = std::make_shared<MultiChannel>(
        channels, MultiChannelIndicatorMode::PlatformBadgeAlways);

    const auto key = name.toLower();
    const auto accepted = acceptedBroadcasts.constFind(key);
    if (broadcasts.complete() && accepted != acceptedBroadcasts.cend() &&
        accepted->broadcasts == broadcasts)
    {
        // The browser can be on either platform. Restore the user's sending
        // platform, regardless of the order of the two child channels.
        if (accepted->sendingPlatform != platform)
        {
            multi->setActiveChannelIndex(1);
        }

        std::ignore = multi->activeChannelChanged.connect(
            [key, broadcasts, weak = std::weak_ptr(multi)] {
                const auto channel = weak.lock();
                if (!channel ||
                    getApp()->getTwitch()->getWatchingChannel().get() !=
                        channel)
                {
                    return;
                }
                auto remembered = acceptedBroadcasts.find(key);
                if (remembered != acceptedBroadcasts.end() &&
                    remembered->broadcasts == broadcasts)
                {
                    if (const auto *active = channel->activeChannel())
                    {
                        remembered->sendingPlatform = active->platform;
                    }
                }
            });
    }

    getApp()->getTwitch()->setWatchingChannel(std::move(multi));
}

void offerOrOpen(const WatchingView &view, const Broadcasts &broadcasts)
{
    if (!view.current())
    {
        return;
    }

    const auto key = view.name.toLower();
    const auto accepted = acceptedBroadcasts.constFind(key);
    if (broadcasts.complete() && accepted != acceptedBroadcasts.cend())
    {
        if (accepted->broadcasts == broadcasts)
        {
            openMultiChat(view.name, view.platform, broadcasts);
            return;
        }
        acceptedBroadcasts.remove(key);
    }

    const auto platform =
        view.platform == Platform::Kick ? u"Twitch"_s : u"Kick"_s;
    const auto text =
        u"%1 is also live on %2. Open both chats as Multi Chat?"_s.arg(
            view.name, platform);
    MessageBuilder builder(systemMessage, text);
    builder.emplace<LinebreakElement>(MessageElementFlag::Text);
    // Keep the identities attached to the exact offer the user accepts.
    const auto offer =
        QStringList{view.name, broadcasts.twitchId, broadcasts.kickStart}.join(
            u'\n');
    builder
        .emplace<TextElement>(u"Accept"_s, MessageElementFlag::Text,
                              MessageColor::Link)
        ->setLink({Link::WatchMultiChat, offer});
    builder->flags.set(MessageFlag::DoNotLog);
    builder->messageText += u" Accept"_s;
    builder->searchText = builder->messageText;
    if (const auto proxy = view.proxy.lock())
    {
        proxy->addMessage(builder.release(), MessageContext::Repost);
    }
}

}  // namespace

void checkWatchingMultiChat(Split *split)
{
    if (split->getIndirectChannel().getType() != Channel::Type::TwitchWatching)
    {
        return;
    }

    const auto channel = split->getChannel();
    if (!channel->isTwitchOrKickChannel())
    {
        return;
    }

    const WatchingView view{
        QPointer(split),
        split->getChannelView().channel(),
        channel->getName(),
        channel->isKickChannel() ? Platform::Kick : Platform::Twitch,
    };

    // Most channels need just one lookup. Query the primary broadcast identity
    // only when the other platform has a live stream.
    lookupLiveSession(otherPlatform(view.platform), view.name,
                      [view](const LiveSession &other) {
                          if (!other.live || !view.current())
                          {
                              return;
                          }

                          lookupLiveSession(
                              view.platform, view.name,
                              [view, other](const LiveSession &primary) {
                                  const Broadcasts broadcasts =
                                      view.platform == Platform::Kick
                                          ? Broadcasts{other.id, primary.id}
                                          : Broadcasts{primary.id, other.id};
                                  offerOrOpen(view, broadcasts);
                              });
                      });
}

void acceptWatchingMultiChat(Split *split, const QString &offer)
{
    if (split->getIndirectChannel().getType() != Channel::Type::TwitchWatching)
    {
        return;
    }

    const auto watching = getApp()->getTwitch()->getWatchingChannel().get();
    const auto parts = offer.split(u'\n');
    if (parts.size() != 3 ||
        watching != split->getChannelView().underlyingChannel() ||
        !watching->isTwitchOrKickChannel() || watching->getName() != parts[0])
    {
        return;
    }

    const Broadcasts broadcasts{parts[1], parts[2]};
    const auto platform =
        watching->isKickChannel() ? Platform::Kick : Platform::Twitch;
    if (broadcasts.complete())
    {
        acceptedBroadcasts.insert(parts[0].toLower(),
                                  AcceptedBroadcast{broadcasts, platform});
    }
    openMultiChat(parts[0], platform, broadcasts);
}

}  // namespace chatterino
