// SPDX-License-Identifier: GPL-3.0-only
#include <QtCore/QPointer>
#include <QtCore/QThread>
#include <QtMultimedia/QAudioOutput>
#include <QtMultimedia/QMediaPlayer>

namespace {
using Setter = void (*)(QMediaPlayer *, QAudioOutput *);

// One observer per player. Qt owns it and disconnects it on destruction.
class AudioObserver final : public QObject {
public:
    QPointer<QAudioOutput> saved;

    AudioObserver(QMediaPlayer *player, Setter set) : QObject(player)
    {
        connect(player, &QMediaPlayer::playbackStateChanged, this,
                [this, player, set](QMediaPlayer::PlaybackState state) {
            if (player->playbackState() != state)
                return;
            if (state == QMediaPlayer::PlayingState) {
                if (saved && !player->audioOutput() && saved->thread() == thread()) {
                    auto *output = saved.data();
                    saved.clear();
                    set(player, output);
                }
                return;
            }
            // Let synchronous slots finish before releasing a paused/stopped stream.
            QMetaObject::invokeMethod(this, [this, player, set] {
                auto *output = player->audioOutput();
                if (player->playbackState() == QMediaPlayer::PlayingState ||
                    !output || output->thread() != thread())
                    return;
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
        AudioObserver *observer = nullptr;
        for (auto *child : player->children()) {
            observer = dynamic_cast<AudioObserver *>(child);
            if (observer)
                break;
        }
        if (observer)
            observer->saved.clear();
        else if (output && output->thread() == player->thread())
            new AudioObserver(player, set);
    }
    set(player, output);
}
