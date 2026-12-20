#define MAXECO_TEST_CONTROLS
#include "../src/controls.cpp"
#include <cassert>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale("pt_BR"));
    Controls panel(40, {"1", "1", "0", "1", "1"});
    panel.show();
    app.processEvents();
    auto buttons = panel.findChildren<QPushButton *>();
    auto sliders = panel.findChildren<QSlider *>();
    auto spins = panel.findChildren<QSpinBox *>();
    assert(!sliders[DDR]->isEnabled() && !buttons[DDR]->isEnabled());
    assert(panel.selection() == parse_profile("c40.40.0.0.1"));
    buttons[GPU]->click();
    assert(panel.selection() == parse_profile("c0.40.0.0.0"));
    spins[GPU]->setValue(80);
    assert(sliders[GPU]->value() == 80 && panel.selection() == parse_profile("c0.80.0.0.0"));
    if (argc == 2) assert(panel.grab().save(argv[1]));
    buttons[CPU]->click();
    assert(panel.selection() == parse_profile("c50.0.0.0.0"));
    buttons[NVME]->click();
    assert(panel.selection() == parse_profile("c0.0.0.1.0"));
    buttons[FANS]->click();
    assert(panel.selection() == parse_profile("c0.0.0.0.1"));
    buttons[COMPONENTS]->click();
    assert(panel.selection() == 0);
    buttons.last()->click();
    assert(panel.result() == QDialog::Accepted);
    Controls custom(parse_profile("c1.99.100.1.1"), {"1","1","1","1","1"});
    assert(custom.selection() == parse_profile("c1.99.100.1.1"));
    for (int level = 101; level <= parse_profile("c100.100.100.1.1"); level++) {
        char s[17];
        format_profile(s, level);
        assert(parse_profile(s) == level);
    }
    puts("Qt controls and all custom profiles OK");
}
