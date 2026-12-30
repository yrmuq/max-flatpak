#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#include <QtMultimedia/QAudioOutput>
#include <QtMultimedia/QMediaPlayer>
#include <cassert>
#include <iostream>
#include <memory>
#include <poll.h>
#include <vector>

static void wait_for(auto ready)
{
    QElapsedTimer timer;
    timer.start();
    while (!ready() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents();
        QThread::msleep(10);
    }
    assert(ready());
}

static void check_stream(const char *phase)
{
    std::cout << phase << std::endl;
    pollfd input{0, POLLIN, 0};
    wait_for([&]{ return poll(&input, 1, 0) > 0; });
    assert(std::cin.get() == '1');
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QMediaPlayer player;
    auto output = std::make_unique<QAudioOutput>();
    player.setAudioOutput(output.get());
    player.setLoops(1);
    player.setSource(QUrl::fromLocalFile(QString::fromUtf8(argv[1])));
    player.play();
    wait_for([&]{ return player.position() > 100; });
    check_stream("playing");
    player.pause();
    wait_for([&]{ return !player.audioOutput(); });
    assert(player.playbackState() == QMediaPlayer::PausedState);
    const auto position = player.position();
    assert(position > 0);
    check_stream("paused");
    std::vector<std::unique_ptr<QMediaPlayer>> others;
    for (int i = 0; i < 130; ++i) {
        others.emplace_back(std::make_unique<QMediaPlayer>());
        auto *other = others.back().get();
        other->setAudioOutput(new QAudioOutput(other));
    }
    player.play();
    assert(player.audioOutput() == output.get());
    wait_for([&]{ return player.position() > position; });
    check_stream("resumed");
    player.stop();
    player.play();
    QCoreApplication::processEvents();
    assert(player.audioOutput() == output.get());
    // Let the new playback stream start before measuring its shutdown.
    wait_for([&]{ return player.position() > 100; });
    check_stream("restarted");
    player.stop();
    wait_for([&]{ return !player.audioOutput(); });
    check_stream("stopped");
    output.reset();
    player.play();
    assert(!player.audioOutput());
    player.stop();
    QAudioOutput replacement;
    player.setAudioOutput(&replacement);
    player.play();
    wait_for([&]{ return player.mediaStatus() == QMediaPlayer::EndOfMedia; });
    wait_for([&]{ return !player.audioOutput(); });
    check_stream("finished");

    player.play();
    wait_for([&]{ return player.position() > 100; });
    player.pause();
    wait_for([&]{ return !player.audioOutput(); });
    QMediaPlayer second;
    second.setAudioOutput(&replacement);
    second.setSource(player.source());
    second.play();
    wait_for([&]{ return second.position() > 100; });
    player.play();
    QCoreApplication::processEvents();
    assert(!player.audioOutput());
    assert(second.audioOutput() == &replacement);
    second.pause();
    second.setAudioOutput(nullptr);
    QAudioOutput fresh;
    second.setAudioOutput(&fresh);
    QCoreApplication::processEvents();
    assert(second.audioOutput() == &fresh);
    second.play();
    second.pause();
    second.setAudioOutput(nullptr);
    second.setAudioOutput(&fresh);
    QCoreApplication::processEvents();
    assert(second.audioOutput() == &fresh);
}
