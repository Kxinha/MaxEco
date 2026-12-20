// A short-lived, unprivileged editor. Only Apply returns a profile to the tray.
#include "profile.h"
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QLabel>
#include <QLocale>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cstdio>

class Controls : public QDialog {
    profile values;
    QSlider *sliders[NVME] = {};
    QCheckBox *checks[COMPONENTS] = {};
    bool pt = QLocale().language() == QLocale::Portuguese;
    QString label(const char *en, const char *br) const { return QString::fromUtf8(pt ? br : en); }

    void isolate(int which)
    {
        for (int i = 0; i < COMPONENTS; ++i) {
            if (i < NVME) sliders[i]->setValue(i == which ? (values.v[i] ? values.v[i] : 50) : 0);
            else checks[i]->setChecked(i == which);
        }
    }

public:
    Controls(int level, const QList<QByteArray> &caps) : values(unpack_profile(level))
    {
        setWindowTitle("MaxEco");
        setWindowIcon(QIcon::fromTheme("maxeco"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(24, 22, 24, 18);
        layout->setSpacing(14);
        auto *title = new QLabel(label("Hardware controls", "Controles de hardware"));
        QFont font = title->font();
        font.setPointSizeF(font.pointSizeF() * 1.45);
        font.setWeight(QFont::DemiBold);
        title->setFont(font);
        layout->addWidget(title);
        auto *intro = new QLabel(label("0% leaves the component alone. 100% requests the lowest limit.\nThe percentage is a setting, not a measurement of power saved.",
                                       "0% deixa o componente livre. 100% pede o menor limite disponível.\nA porcentagem indica o ajuste, não a economia medida."));
        layout->addWidget(intro);
        auto *grid = new QGridLayout;
        layout->addLayout(grid);
        grid->setHorizontalSpacing(12);
        grid->setVerticalSpacing(5);
        grid->setColumnStretch(1, 1);
        const QString names[] = {"CPU", "GPU", "RAM", "SSD", label("Fans", "Ventoinhas")};
        const QString hints[] = {
            label("Maximum CPU frequency", "Frequência máxima do processador"),
            label("AMD and NVIDIA limits, including supported NVIDIA clocks", "Limites AMD e NVIDIA, incluindo clocks NVIDIA compatíveis"),
            label("Memory controller frequency via devfreq", "Frequência do controlador de memória via devfreq"),
            label("The driver decides when the SSD can idle. No speed cap.", "O driver decide quando entrar em repouso. Sem limite de velocidade."),
            label("Nuvoton motherboard fans only", "Somente ventoinhas da placa-mãe com chip Nuvoton")
        };
        for (int i = 0; i < COMPONENTS; i++) {
            int row = 3 * i;
            bool available = caps.value(i) == "1";
            if (!available) values.v[i] = 0;
            auto *line = new QFrame;
            line->setFrameShape(QFrame::HLine);
            line->setFrameShadow(QFrame::Sunken);
            grid->addWidget(line, row, 0, 1, 4);
            auto *name = new QLabel("<b>" + names[i] + "</b>");
            grid->addWidget(name, row + 1, 0);
            if (i < NVME) {
                auto *slider = sliders[i] = new QSlider(Qt::Horizontal);
                auto *number = new QSpinBox;
                number->setRange(0, 100);
                number->setSuffix("%");
                number->setValue(values.v[i]);
                slider->setRange(0, 100);
                slider->setValue(values.v[i]);
                slider->setMinimumWidth(170);
                slider->setAccessibleName(names[i]);
                number->setAccessibleName(names[i]);
                connect(number, &QSpinBox::valueChanged, slider, &QSlider::setValue);
                connect(slider, &QSlider::valueChanged, number, &QSpinBox::setValue);
                connect(slider, &QSlider::valueChanged, this, [this,i](int n){ values.v[i] = n; });
                slider->setEnabled(available);
                number->setEnabled(available);
                grid->addWidget(slider, row + 1, 1);
                grid->addWidget(number, row + 1, 2);
            } else {
                auto *box = checks[i] = new QCheckBox(i == NVME
                    ? label("Allow idle power saving on PCIe NVMe", "Permitir economia em repouso no NVMe PCIe")
                    : label("Quiet temperature curve", "Curva silenciosa por temperatura"));
                box->setChecked(values.v[i]);
                box->setEnabled(available);
                connect(box, &QCheckBox::toggled, this, [this,i](bool on){ values.v[i] = on; });
                grid->addWidget(box, row + 1, 1, 1, 2);
            }
            auto *only = new QPushButton(label("Only this", "Só este"));
            only->setAccessibleName(only->text() + " " + names[i]);
            only->setEnabled(available);
            only->setAutoDefault(false);
            connect(only, &QPushButton::clicked, this, [this,i]{ isolate(i); });
            grid->addWidget(only, row + 1, 3);
            auto *hint = new QLabel(available ? hints[i] :
                label("Unavailable", "Indisponível") + " · " + hints[i]);
            QFont small = hint->font();
            small.setPointSizeF(small.pointSizeF() * .92);
            hint->setFont(small);
            grid->addWidget(hint, row + 2, 1, 1, 3);
        }

        auto *buttons = new QHBoxLayout;
        layout->addLayout(buttons);
        auto *clear = new QPushButton(label("Reset all", "Zerar tudo"));
        clear->setAutoDefault(false);
        connect(clear, &QPushButton::clicked, this, [this]{ isolate(-1); });
        buttons->addWidget(clear);
        buttons->addStretch();
        auto *cancel = new QPushButton(label("Cancel", "Cancelar"));
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        buttons->addWidget(cancel);
        auto *apply = new QPushButton(label("Apply", "Aplicar"));
        apply->setDefault(true);
        connect(apply, &QPushButton::clicked, this, &QDialog::accept);
        buttons->addWidget(apply);
        resize(qMax(570, sizeHint().width()), sizeHint().height());
    }

    int selection() const { return pack_profile(values); }
};

#ifndef MAXECO_TEST_CONTROLS
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setDesktopFileName("maxeco");
    if (argc != 2) return 2;
    bool numeric = false;
    int level = QByteArray(argv[1]).toInt(&numeric);
    if (!numeric) level = parse_profile(argv[1]);
    if (level < 0 || (numeric && level > 100)) return 2;
    QProcess probe;
    probe.start(app.applicationDirPath() + "/maxeco-helper", {"capabilities"});
    if (!probe.waitForFinished(8000) || probe.exitCode() != 0) return 2;
    auto caps = probe.readAllStandardOutput().trimmed().split('\n');
    if (caps.size() != COMPONENTS) return 2;
    Controls controls(level, caps);
    if (controls.exec() != QDialog::Accepted) return 1;
    char text[24];
    int selected = controls.selection();
    format_profile(text, selected);
    puts(selected ? text : "c0.0.0.0.0");
    return 0;
}
#endif
