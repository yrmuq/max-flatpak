// SPDX-License-Identifier: GPL-3.0-only
#include <QtCore/QPointer>
#include <QtCore/QThread>
#include <QtMultimedia/QAudioOutput>
#include <QtMultimedia/QMediaPlayer>

namespace {
using Setter = void (*)(QMediaPlayer *, QAudioOutput *);

template <typename T> T *childOf(QObject *parent)
{
    for (auto *child : parent->children()) {
        if (auto *match = dynamic_cast<T *>(child))
            return match;
    }
    return nullptr;
}

// Transferring an output to another player cancels its pending restore.
class Reservation final : public QObject {
public:
    using QObject::QObject;
    QPointer<QMediaPlayer> owner;
};

// One observer per player. Qt owns it and disconnects it on destruction.
class AudioObserver final : public QObject {
public:
    QPointer<QAudioOutput> saved;
    quint64 generation = 0;

    AudioObserver(QMediaPlayer *player, Setter set) : QObject(player)
    {
        connect(player, &QMediaPlayer::playbackStateChanged, this,
                [this, player, set](QMediaPlayer::PlaybackState state) {
            if (player->playbackState() != state)
                return;
            const auto revision = ++generation;
            if (state == QMediaPlayer::PlayingState) {
                auto *output = saved.data();
                saved.clear();
                if (output && !player->audioOutput() && output->thread() == thread()) {
                    auto *reservation = childOf<Reservation>(output);
                    if (reservation && reservation->owner == player) {
                        reservation->owner.clear();
                        set(player, output);
                    }
                }
                return;
            }
            // Let synchronous slots finish before releasing a paused/stopped stream.
            const QPointer<QAudioOutput> output = player->audioOutput();
            QMetaObject::invokeMethod(this, [this, player, set, output, revision] {
                if (revision != generation || !output || output != player->audioOutput() ||
                    player->playbackState() == QMediaPlayer::PlayingState ||
                    output->thread() != thread())
                    return;
                auto *reservation = childOf<Reservation>(output);
                if (!reservation)
                    reservation = new Reservation(output);
                reservation->owner = player;
                saved = output;
                set(player, nullptr);
            }, Qt::QueuedConnection);
        });
    }
};
}

extern "C" void max_watch_audio(QMediaPlayer *player, QAudioOutput *output, Setter set)
{
    if (player->thread() == QThread::currentThread()) {
        const bool local = output && output->thread() == player->thread();
        if (local) {
            if (auto *reservation = childOf<Reservation>(output))
                reservation->owner.clear();
        }
        if (auto *observer = childOf<AudioObserver>(player)) {
            ++observer->generation;
            observer->saved.clear();
        } else if (local) {
            new AudioObserver(player, set);
        }
    }
    set(player, output);
}
