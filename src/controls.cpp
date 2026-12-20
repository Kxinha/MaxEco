// A short-lived, unprivileged editor. Only Apply returns a profile to the tray.
#include "profile.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <QSocketNotifier>
#include <QSpinBox>
#include <QVBoxLayout>
#include <sys/socket.h>
#include <unistd.h>

class Controls : public QDialog {
    profile values;
    QComboBox *disks = nullptr;
    QSlider *sliders[NVME] = {};
    QCheckBox *checks[COMPONENTS] = {};

    QLabel *status = new QLabel(this);
    level_t submitted = -1;

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape) { event->accept(); return; }
        QDialog::keyPressEvent(event);
    }

    void edited()
    {
        if (selection() != submitted) status->clear();
    }

    void isolate(int which)
    {
        for (int i = 0; i < COMPONENTS; ++i) {
            if (i < NVME) sliders[i]->setValue(i == which ? (values.v[i] ? values.v[i] : 50) : 0);
            else checks[i]->setChecked(i == which);
        }
    }

public:
    Controls(level_t level, const QList<QByteArray> &caps, const QList<QByteArray> &devices = {},
             int channel = -1) : values(unpack_profile(level))
    {
        setLocale(QLocale(QLocale::English));
        setWindowTitle("MaxEco");
        setWindowIcon(QIcon::fromTheme("maxeco"));
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(24, 22, 24, 18);
        layout->setSpacing(14);
        auto *title = new QLabel(QStringLiteral("MaxEco  ·  Hardware controls"));
        QFont font = title->font();
        font.setPointSizeF(font.pointSizeF() * 1.45);
        font.setWeight(QFont::DemiBold);
        title->setFont(font);
        layout->addWidget(title);
        auto *intro = new QLabel(QStringLiteral(
            "0% leaves the component unchanged. 100% requests the lowest limit.\n"
            "Actual power savings depend on your hardware and workload."));
        layout->addWidget(intro);
        auto *grid = new QGridLayout;
        layout->addLayout(grid);
        grid->setHorizontalSpacing(12);
        grid->setVerticalSpacing(5);
        grid->setColumnStretch(1, 1);
        const QString names[] = {"CPU", "GPU", "RAM", "SSD", "Fans"};
        const QString hints[] = {
            QStringLiteral("Maximum CPU frequency"),
            QStringLiteral("AMD and NVIDIA limits, including supported NVIDIA clocks"),
            QStringLiteral("Memory controller frequency via devfreq"),
            QStringLiteral("The driver decides when the SSD can idle. No speed cap."),
            QStringLiteral("Nuvoton motherboard fans only")
        };
        disks = new QComboBox;
        disks->setAccessibleName(QStringLiteral("NVMe controller"));
        disks->addItem(QStringLiteral("Choose a drive…"), 0);
        for (const auto &line : devices) {
            const auto fields = line.split('\t');
            if (fields.size() != 5) continue;
            const level_t key = fields[0].toLongLong();
            if (key < 100000000000LL || key >= radix(NVME)) continue;
            const QString desc = QString("%1  ·  %2  ·  …%3").arg(QString::fromUtf8(fields[1]),
                                 QString::fromUtf8(fields[2]), QString::fromUtf8(fields[3]));
            disks->addItem(desc, key);
            if (values.v[NVME] == key) disks->setCurrentIndex(disks->count() - 1);
        }
        bool missing = values.v[NVME] && !disks->currentIndex();
        if (missing) values.v[NVME] = 0;
        for (int i = 0; i < COMPONENTS; i++) {
            int row = 3 * i + (i > NVME);
            bool available = caps.value(i) == "1" && (i != NVME || disks->count() > 1);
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
                connect(slider, &QSlider::valueChanged, this, [this,i](int n){ values.v[i] = n; edited(); });
                slider->setEnabled(available);
                number->setEnabled(available);
                grid->addWidget(slider, row + 1, 1);
                grid->addWidget(number, row + 1, 2);
            } else {
                auto *box = checks[i] = new QCheckBox(i == NVME
                    ? QStringLiteral("Allow idle power saving on PCIe NVMe")
                    : QStringLiteral("Quiet temperature curve"));
                box->setChecked(values.v[i]);
                box->setEnabled(available);
                connect(box, &QCheckBox::toggled, this, [this,i](bool on){
                    values.v[i] = i == NVME && on ? disks->currentData().toLongLong() : on;
                    edited();
                });
                grid->addWidget(box, row + 1, 1, 1, 2);
            }
            auto *only = new QPushButton(QStringLiteral("Only this"));
            only->setAccessibleName(only->text() + " " + names[i]);
            only->setEnabled(available);
            only->setAutoDefault(false);
            connect(only, &QPushButton::clicked, this, [this,i]{ isolate(i); });
            grid->addWidget(only, row + 1, 3);
            if (i == NVME) {
                disks->setEnabled(available);
                grid->addWidget(disks, row + 2, 1, 1, 3);
                row++;
                auto updateChoice = [this,only](int index) {
                    checks[NVME]->setEnabled(index > 0);
                    only->setEnabled(index > 0);
                    if (!index) checks[NVME]->setChecked(false);
                    if (checks[NVME]->isChecked()) values.v[NVME] = disks->currentData().toLongLong();
                    edited();
                };
                updateChoice(disks->currentIndex());
                connect(disks, &QComboBox::currentIndexChanged, this, updateChoice);
            }
            auto *hint = new QLabel(available ? hints[i] :
                QStringLiteral("Unavailable") + " · " + hints[i]);
            if (i == NVME && missing)
                hint->setText(QStringLiteral("Saved drive unavailable. No substitute selected."));
            QFont small = hint->font();
            small.setPointSizeF(small.pointSizeF() * .92);
            hint->setFont(small);
            grid->addWidget(hint, row + 2, 1, 1, 3);
        }

        auto *buttons = new QHBoxLayout;
        layout->addLayout(buttons);
        auto *clear = new QPushButton(QStringLiteral("Reset all"));
        clear->setAutoDefault(false);
        connect(clear, &QPushButton::clicked, this, [this]{ isolate(-1); });
        buttons->addWidget(clear);
        buttons->addStretch();
        buttons->addWidget(status);
        auto *apply = new QPushButton(QStringLiteral("Apply"));
        apply->setDefault(true);
        buttons->addWidget(apply);
        connect(apply, &QPushButton::clicked, this, [this, apply, channel] {
            char text[32];
            submitted = selection();
            format_profile(text, submitted);
            QByteArray packet(submitted ? text : "c0.0.0.0.0");
            if (send(channel, packet.constData(), packet.size(), MSG_NOSIGNAL) != packet.size()) {
                status->setText(QStringLiteral("Restart MaxEco to apply changes."));
                return;
            }
            status->setText(QStringLiteral("Applying…"));
            apply->setEnabled(false);
        });
        if (channel >= 0) {
            auto *in = new QSocketNotifier(channel, QSocketNotifier::Read, this);
            connect(in, &QSocketNotifier::activated, this, [this, apply, channel, in] {
                char reply;
                if (recv(channel, &reply, 1, MSG_DONTWAIT) != 1) {
                    in->setEnabled(false);
                    apply->setEnabled(false);
                    status->setText(QStringLiteral("Restart MaxEco to apply changes."));
                    return;
                }
                apply->setEnabled(true);
                if (reply == TRAY_PRESET) status->setText(QStringLiteral("Tray preset selected"));
                else if (reply != APPLIED && reply != UNCHANGED) status->setText(QStringLiteral("Could not apply all settings"));
                else if (submitted != selection()) status->clear();
                else status->setText(reply == APPLIED ? QStringLiteral("Applied") : QStringLiteral("Already selected"));
            });
        }
        resize(qMax(570, sizeHint().width()), sizeHint().height());
    }

    level_t selection() const { return pack_profile(values); }
};

#ifndef MAXECO_TEST_CONTROLS
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setDesktopFileName("maxeco");
    if (argc != 2) return 2;
    bool numeric = false;
    level_t level = QByteArray(argv[1]).toInt(&numeric);
    if (!numeric) level = parse_profile(argv[1]);
    if (level < 0 || (numeric && level > 100)) return 2;
    QProcess probe;
    probe.start(app.applicationDirPath() + "/maxeco-helper", {"capabilities"});
    if (!probe.waitForFinished(8000) || probe.exitCode() != 0) return 2;
    auto caps = probe.readAllStandardOutput().trimmed().split('\n');
    if (caps.size() != COMPONENTS) return 2;
    QList<QByteArray> devices;
    if (caps[NVME] == "1") {
        probe.start(app.applicationDirPath() + "/maxeco-helper", {"drives"});
        if (probe.waitForFinished(5000) && probe.exitCode() == 0)
            devices = probe.readAllStandardOutput().split('\n');
    }
    // The tray passes a full-duplex socket on stdout.
    Controls controls(level, caps, devices, STDOUT_FILENO);
    controls.exec();
    return 0;
}
#endif
