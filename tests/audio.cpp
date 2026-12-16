#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#include <QtMultimedia/QAudioOutput>
#include <QtMultimedia/QMediaPlayer>
#include <cassert>
#include <memory>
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
    player.pause();
    wait_for([&]{ return !player.audioOutput(); });
    assert(player.playbackState() == QMediaPlayer::PausedState);
    const auto position = player.position();
    assert(position > 0);
    std::vector<std::unique_ptr<QMediaPlayer>> others;
    for (int i = 0; i < 130; ++i) {
        others.emplace_back(std::make_unique<QMediaPlayer>());
        auto *other = others.back().get();
        other->setAudioOutput(new QAudioOutput(other));
    }
    player.play();
    assert(player.audioOutput() == output.get());
    wait_for([&]{ return player.position() > position; });
    player.stop();
    player.play();
    QCoreApplication::processEvents();
    assert(player.audioOutput() == output.get());
    player.stop();
    wait_for([&]{ return !player.audioOutput(); });
    output.reset();
    player.play();
    assert(!player.audioOutput());
    player.stop();
    QAudioOutput replacement;
    player.setAudioOutput(&replacement);
    player.play();
    wait_for([&]{ return player.mediaStatus() == QMediaPlayer::EndOfMedia; });
    wait_for([&]{ return !player.audioOutput(); });
}
