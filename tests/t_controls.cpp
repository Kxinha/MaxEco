#define MAXECO_TEST_CONTROLS
#include "../src/controls.cpp"
#include <cassert>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale("pt_BR"));
    QList<QByteArray> disks = {"123456789012\tnvme0\tSSD 1 TB\tA321\ton",
                               "987654321012\tnvme1\tSSD 1 TB\tB456\ton"};
    int fd[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fd) == 0);
    Controls panel(40, {"1", "1", "0", "1", "1"}, disks, fd[0]);
    panel.show();
    app.processEvents();
    auto buttons = panel.findChildren<QPushButton *>();
    auto sliders = panel.findChildren<QSlider *>();
    auto spins = panel.findChildren<QSpinBox *>();
    assert(QLocale().language() == QLocale::Portuguese);
    assert(panel.locale().language() == QLocale::English);
    for (int i = 0; i < COMPONENTS; i++) assert(buttons[i]->text() == "Only this");
    assert(buttons[COMPONENTS]->text() == "Reset all");
    assert(buttons.size() == COMPONENTS + 2);
    assert(buttons.last()->text() == "Apply");
    assert(!sliders[DDR]->isEnabled() && !buttons[DDR]->isEnabled());
    assert(panel.selection() == parse_profile("c40.40.0.0.1"));
    buttons[GPU]->click();
    assert(panel.selection() == parse_profile("c0.40.0.0.0"));
    spins[GPU]->setValue(80);
    assert(sliders[GPU]->value() == 80 && panel.selection() == parse_profile("c0.80.0.0.0"));
    if (argc == 2) assert(panel.grab().save(argv[1]));
    auto apply = [&](const char *expected, char reply) {
        buttons.last()->click();
        assert(panel.isVisible() && !buttons.last()->isEnabled());
        char packet[32];
        int n = recv(fd[1], packet, sizeof packet, MSG_DONTWAIT);
        assert(n > 0 && QByteArray(packet, n) == expected);
        assert(send(fd[1], &reply, 1, MSG_NOSIGNAL) == 1);
        app.processEvents();
        assert(panel.isVisible() && buttons.last()->isEnabled());
    };
    apply("c0.80.0.0.0", APPLIED);
    apply("c0.80.0.0.0", UNCHANGED);
    buttons[CPU]->click();
    apply("c50.0.0.0.0", APPLY_FAILED);
    assert(panel.selection() == parse_profile("c50.0.0.0.0"));
    auto *disk = panel.findChild<QComboBox *>();
    assert(disk && !disk->currentIndex() && !buttons[NVME]->isEnabled());
    assert(disk->currentText() == QStringLiteral("Choose a drive…"));
    assert(disk->accessibleName() == "NVMe controller");
    disk->setCurrentIndex(2);
    buttons[NVME]->click();
    assert(panel.selection() == parse_profile("c0.0.0.987654321012.0"));
    disk->setCurrentIndex(1);
    assert(panel.selection() == parse_profile("c0.0.0.123456789012.0"));
    if (argc == 2) assert(panel.grab().save(QString(argv[1]) + ".ssd.png"));
    apply("c0.0.0.123456789012.0", APPLIED);
    disk->setCurrentIndex(0);
    assert(panel.selection() == 0);
    buttons[FANS]->click();
    assert(panel.selection() == parse_profile("c0.0.0.0.1"));
    buttons[COMPONENTS]->click();
    assert(panel.selection() == 0);
    apply("c0.0.0.0.0", APPLIED);
    buttons[GPU]->click();
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    app.sendEvent(&panel, &escape);
    assert(panel.isVisible());
    assert(panel.close() && !panel.isVisible());
    char extra;
    assert(recv(fd[1], &extra, 1, MSG_DONTWAIT) == -1 && errno == EAGAIN);
    close(fd[0]);
    close(fd[1]);
    Controls custom(parse_profile("c1.99.100.123456789012.1"), {"1","1","1","1","1"}, disks);
    assert(custom.selection() == parse_profile("c1.99.100.123456789012.1"));
    Controls missing(parse_profile("c1.99.100.333333333333.1"), {"1","1","1","1","1"}, disks);
    assert(missing.selection() == parse_profile("c1.99.100.0.1"));
    for (level_t key : {0LL, 100000000000LL, 999999999999LL}) {
        for (int i = 0; i <= 100; i++) {
            profile p = {{i, 100-i, 100, key, i%2}};
            char s[32];
            format_profile(s, pack_profile(p));
            assert(parse_profile(s) == pack_profile(p));
        }
    }
    puts("Qt controls and custom profiles OK");
}
