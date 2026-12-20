/* update-dialog: the Qt window of the update script.
 *
 *   update-dialog ask      --app NAME --icon ICON --heading TEXT --text TEXT [--from A --to B]
 *                          [--yes LABEL] [--no LABEL]          exit 0 = yes, 1 = no
 *   update-dialog info     --app NAME --icon ICON --heading TEXT --text TEXT
 *   update-dialog error    --app NAME --icon ICON --heading TEXT --text TEXT
 *   update-dialog progress --app NAME --icon ICON --heading TEXT --text TEXT
 *
 * progress stays open and reads lines from stdin:
 *   text MESSAGE            new line under the heading
 *   heading MESSAGE         new heading
 *   done HEADING<TAB>TEXT   finished: a check mark, closes by itself after a few seconds
 *   fail HEADING<TAB>TEXT   failed: an error mark and an OK button
 * A backslash followed by n inside a message is a line break.
 * End of input closes it, unless it shows done or fail.
 *
 * ICON is a name from the icon theme or an absolute path. --desktop NAME sets the desktop file
 * name, so the window gets the application's icon on the task bar. Any exit other than 0 and 1
 * (no Qt, no display) tells the script to fall back to kdialog, zenity or a notification.
 *
 * Tests: UPDATE_DIALOG_ANSWER=yes|no answers by itself, UPDATE_DIALOG_SHOT=PREFIX saves
 * PREFIX-STATE.png each time the window changes.
 *
 * MIT license.
 */
#include <QApplication>
#include <QDialog>
#include <QFile>
#include <QFont>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QSocketNotifier>
#include <QTimer>
#include <QVBoxLayout>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace {

struct Opts {
    QString mode, app = QStringLiteral("Update"), icon, heading, text, from, to, desktop;
    QString yes = QStringLiteral("Update now"), no = QStringLiteral("Later");
};

QIcon themed(const QString &name, const char *fallback)
{
    if (name.startsWith(QLatin1Char('/')) && QFile::exists(name)) return QIcon(name);
    QIcon i = QIcon::fromTheme(name);
    return i.isNull() ? QIcon::fromTheme(QString::fromLatin1(fallback)) : i;
}

class Window : public QDialog {
public:
    explicit Window(const Opts &o) : opts(o)
    {
        setLocale(QLocale(QLocale::English));
        setWindowTitle(o.app);
        appIcon = themed(o.icon, "system-software-update");
        setWindowIcon(appIcon);
        setMinimumWidth(460);
        setMaximumWidth(620);

        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(24, 22, 24, 18);
        outer->setSpacing(18);
        auto *top = new QHBoxLayout;
        top->setSpacing(20);
        iconLabel = new QLabel;
        iconLabel->setFixedSize(72, 72);
        iconLabel->setAlignment(Qt::AlignCenter);
        top->addWidget(iconLabel, 0, Qt::AlignTop);

        auto *col = new QVBoxLayout;
        col->setSpacing(8);
        heading = new QLabel;
        QFont f = heading->font();
        f.setPointSizeF(f.pointSizeF() * 1.35);
        f.setWeight(QFont::DemiBold);
        heading->setFont(f);
        heading->setWordWrap(true);
        col->addWidget(heading);
        text = new QLabel;
        text->setWordWrap(true);
        text->setTextFormat(Qt::PlainText);
        col->addWidget(text);

        chips = new QWidget;
        auto *cl = new QHBoxLayout(chips);
        cl->setContentsMargins(0, 4, 0, 0);
        cl->setSpacing(8);
        fromChip = chip(o.from, false);
        toChip = chip(o.to, true);
        auto *arrow = new QLabel(QStringLiteral("→"));
        arrow->setEnabled(false);
        cl->addWidget(fromChip);
        cl->addWidget(arrow);
        cl->addWidget(toChip);
        cl->addStretch(1);
        col->addWidget(chips);
        haveChips = !o.from.isEmpty() && !o.to.isEmpty();
        chips->setVisible(haveChips);

        bar = new QProgressBar;
        bar->setRange(0, 0);
        bar->setTextVisible(false);
        bar->setMaximumHeight(10);
        col->addSpacing(4);
        col->addWidget(bar);
        col->addStretch(1);
        top->addLayout(col, 1);
        outer->addLayout(top, 1);

        auto *buttons = new QHBoxLayout;
        buttons->addStretch(1);
        no = new QPushButton(o.no);
        yes = new QPushButton(o.yes);
        ok = new QPushButton(QStringLiteral("OK"));
        yes->setIcon(QIcon::fromTheme(QStringLiteral("download")));
        for (QPushButton *b : {no, yes, ok}) {
            b->setMinimumWidth(110);
            buttons->addWidget(b);
        }
        outer->addLayout(buttons);
        connect(yes, &QPushButton::clicked, this, [this] { done(0); });
        connect(no, &QPushButton::clicked, this, [this] { done(1); });
        connect(ok, &QPushButton::clicked, this, [this] { done(0); });

        heading->setText(o.heading.isEmpty() ? o.app : o.heading);
        text->setText(o.text);
        text->setVisible(!o.text.isEmpty());
        if (o.mode == QLatin1String("ask")) setState(Ask);
        else if (o.mode == QLatin1String("progress")) setState(Busy);
        else if (o.mode == QLatin1String("error")) setState(Failed);
        else setState(Info);
    }

    void feed(const QByteArray &line)
    {
        const QString s = QString::fromUtf8(line).trimmed();
        const int sp = s.indexOf(QLatin1Char(' '));
        const QString cmd = sp < 0 ? s : s.left(sp);
        QString arg = sp < 0 ? QString() : s.mid(sp + 1);
        arg.replace(QLatin1String("\\n"), QLatin1String("\n")); /* a line break inside a message */
        auto split = [&](void) {
            const int t = arg.indexOf(QLatin1Char('\t'));
            heading->setText(t < 0 ? arg : arg.left(t));
            text->setText(t < 0 ? QString() : arg.mid(t + 1));
            text->setVisible(!text->text().isEmpty());
        };
        if (cmd == QLatin1String("text")) {
            text->setText(arg);
            text->setVisible(!arg.isEmpty());
            shot(QStringLiteral("busy-text"));
        } else if (cmd == QLatin1String("heading")) {
            heading->setText(arg);
        } else if (cmd == QLatin1String("done")) {
            split();
            setState(Done);
        } else if (cmd == QLatin1String("fail")) {
            split();
            setState(Failed);
        }
    }

    void inputClosed()
    {
        if (state == Busy) done(0);
    }

    void answerForTests()
    {
        const QByteArray a = qgetenv("UPDATE_DIALOG_ANSWER");
        if (a.isEmpty() || state == Busy) return;
        QTimer::singleShot(350, this, [this, a] { done(state == Ask && a != "yes" ? 1 : 0); });
    }

protected:
    void keyPressEvent(QKeyEvent *e) override
    {
        if (state == Busy && e->key() == Qt::Key_Escape) return; /* the update goes on anyway */
        QDialog::keyPressEvent(e);
    }
    void reject() override
    {
        if (state == Busy) { /* closing hides nothing important: let it go, the script carries on */
            done(0);
            return;
        }
        done(state == Ask ? 1 : 0);
    }

private:
    enum State { Ask, Info, Busy, Done, Failed };

    QLabel *chip(const QString &t, bool accent)
    {
        auto *l = new QLabel(t);
        QFont f = l->font();
        f.setWeight(accent ? QFont::DemiBold : QFont::Normal);
        l->setFont(f);
        l->setStyleSheet(accent
            ? QStringLiteral("QLabel { background: palette(highlight); color: palette(highlighted-text);"
                             " border-radius: 9px; padding: 2px 10px; }")
            : QStringLiteral("QLabel { background: palette(alternate-base); color: palette(text);"
                             " border: 1px solid palette(mid); border-radius: 9px; padding: 1px 9px; }"));
        return l;
    }

    /* the app icon, with a round green check or red cross drawn on its corner */
    QPixmap badge(int kind)
    {
        const qreal dpr = devicePixelRatioF();
        QPixmap p(QSize(72, 72) * dpr);
        p.setDevicePixelRatio(dpr);
        p.fill(Qt::transparent);
        QPainter g(&p);
        g.setRenderHint(QPainter::Antialiasing);
        g.drawPixmap(QRect(4, 4, 64, 64), appIcon.pixmap(QSize(64, 64), dpr));
        if (!kind) return p;
        const QRectF c(44, 44, 26, 26);
        g.setPen(QPen(palette().color(QPalette::Window), 3));
        g.setBrush(kind == 1 ? QColor(0x27, 0xae, 0x60) : QColor(0xda, 0x44, 0x53));
        g.drawEllipse(c);
        QPen mark(Qt::white, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        g.setPen(mark);
        g.setBrush(Qt::NoBrush);
        if (kind == 1) {
            const QPointF pts[3] = {{50.5, 57.5}, {55.0, 62.0}, {63.5, 52.0}};
            g.drawPolyline(pts, 3);
        } else {
            g.drawLine(QPointF(52, 52), QPointF(62, 62));
            g.drawLine(QPointF(62, 52), QPointF(52, 62));
        }
        return p;
    }

    void setState(State s)
    {
        state = s;
        const bool ask = s == Ask, busy = s == Busy;
        iconLabel->setPixmap(badge(s == Done ? 1 : s == Failed ? 2 : 0));
        yes->setVisible(ask);
        no->setVisible(ask);
        ok->setVisible(!ask && !busy);
        bar->setVisible(busy);
        chips->setVisible(haveChips && (ask || busy));
        text->setTextInteractionFlags(s == Failed ? Qt::TextSelectableByMouse : Qt::NoTextInteraction);
        if (ask) {
            yes->setDefault(true);
            yes->setFocus();
        } else if (!busy) {
            ok->setDefault(true);
            ok->setFocus();
        }
        adjustSize();
        if (s == Done) {
            const bool test = !qEnvironmentVariableIsEmpty("UPDATE_DIALOG_ANSWER");
            QTimer::singleShot(test ? 400 : 6000, this, [this] { done(0); });
        }
        QTimer::singleShot(0, this, [this, s] {
            static const char *const names[] = {"ask", "info", "busy", "done", "fail"};
            shot(QString::fromLatin1(names[s]));
            answerForTests();
        });
    }

    void shot(const QString &what)
    {
        const QString prefix = qEnvironmentVariable("UPDATE_DIALOG_SHOT");
        if (prefix.isEmpty()) return;
        adjustSize();
        grab().save(prefix + QLatin1Char('-') + what + QStringLiteral(".png"));
    }

    Opts opts;
    QIcon appIcon;
    State state = Info;
    QLabel *iconLabel, *heading, *text, *fromChip, *toChip;
    QWidget *chips;
    bool haveChips = false;
    QProgressBar *bar;
    QPushButton *yes, *no, *ok;
};

int usage()
{
    std::fputs("usage: update-dialog ask|info|error|progress --app NAME --icon ICON --heading TEXT --text TEXT\n"
               "       [--from VERSION --to VERSION] [--yes LABEL] [--no LABEL] [--desktop NAME]\n", stderr);
    return 2;
}

} // namespace

int main(int argc, char **argv)
{
    Opts o;
    if (argc < 2) return usage();
    o.mode = QString::fromLocal8Bit(argv[1]);
    if (o.mode != QLatin1String("ask") && o.mode != QLatin1String("info") && o.mode != QLatin1String("error") &&
        o.mode != QLatin1String("progress"))
        return usage();
    for (int i = 2; i + 1 < argc; i += 2) {
        const QString k = QString::fromLocal8Bit(argv[i]), v = QString::fromLocal8Bit(argv[i + 1]);
        if (k == QLatin1String("--app")) o.app = v;
        else if (k == QLatin1String("--icon")) o.icon = v;
        else if (k == QLatin1String("--heading")) o.heading = v;
        else if (k == QLatin1String("--text")) o.text = v;
        else if (k == QLatin1String("--from")) o.from = v;
        else if (k == QLatin1String("--to")) o.to = v;
        else if (k == QLatin1String("--yes")) o.yes = v;
        else if (k == QLatin1String("--no")) o.no = v;
        else if (k == QLatin1String("--desktop")) o.desktop = v;
        else return usage();
    }
    /* no display at all: say so with an exit code the script falls back on, instead of Qt's abort */
    if (qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY") &&
        qEnvironmentVariable("QT_QPA_PLATFORM") != QLatin1String("offscreen"))
        return 3;

    QApplication app(argc, argv);
    QApplication::setApplicationName(o.app);
    QApplication::setApplicationDisplayName(o.app);
    if (!o.desktop.isEmpty()) QGuiApplication::setDesktopFileName(o.desktop);
    Window w(o);

    QSocketNotifier *in = nullptr;
    QByteArray pending;
    if (o.mode == QLatin1String("progress")) {
        in = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, &w);
        QObject::connect(in, &QSocketNotifier::activated, &w, [&] {
            char buf[4096];
            const ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
            if (n <= 0) {
                in->setEnabled(false);
                if (!pending.isEmpty()) w.feed(pending);
                pending.clear();
                w.inputClosed();
                return;
            }
            pending.append(buf, int(n));
            int nl;
            while ((nl = pending.indexOf('\n')) >= 0) {
                w.feed(pending.left(nl));
                pending.remove(0, nl + 1);
            }
        });
    }
    QObject::connect(&w, &QDialog::finished, &app, [](int code) { QCoreApplication::exit(code); });
    w.show();
    return app.exec();
}
