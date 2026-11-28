#include <QApplication>
#include <QMainWindow>
#include <QWidget>
#include <QGridLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QSlider>
#include <QTextEdit>
#include <QGroupBox>
#include <QScrollArea>
#include <QTcpSocket>
#include <QNetworkProxy>
#include <QDesktopServices>
#include <QUrl>
#include <QUrlQuery>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QTabWidget>
#include <QSignalBlocker>
#include <QFrame>
#include <QStyle>
#include <algorithm>
#include <cmath>
#include <limits>
#include "chat.h"
#include "graph.h"
#include "../common/connection.h"
#include "../common/expression.h"

static QLabel* label(const QString& text) {
    auto* item = new QLabel(text);
    item->setObjectName("fieldLabel");
    return item;
}

class MainWindow : public QMainWindow {
public:
    MainWindow() {
        setWindowTitle("Plot-Chat");
        resize(1150, 780);
        auto* central = new QWidget;
        setCentralWidget(central);
        auto* outer = new QVBoxLayout(central);
        outer->setContentsMargins(24, 20, 24, 20);
        outer->setSpacing(13);

        auto* top = new QHBoxLayout;
        auto* header = new QLabel("◈  Калькулятор<span style='color:#31c9eb'> Онлайн</span>");
        header->setTextFormat(Qt::RichText);
        header->setObjectName("brand");
        top->addWidget(header);
        top->addStretch();
        indicator_ = new QLabel("●  OFFLINE");
        indicator_->setObjectName("indicator");
        top->addWidget(indicator_);
        outer->addLayout(top);

        auto* connectPanel = new QFrame;
        connectPanel->setObjectName("panel");
        auto* connectLayout = new QHBoxLayout(connectPanel);
        connectLayout->addWidget(label("SERVER IP"));
        host_ = new QLineEdit(defaultServerHost);
        host_->setPlaceholderText("127.0.0.1");
        host_->setMinimumWidth(155);
        connectLayout->addWidget(host_, 1);
        connectLayout->addWidget(label("PORT"));
        port_ = new QSpinBox;
        port_->setRange(1, 65535);
        port_->setValue(defaultChatPort);
        connectLayout->addWidget(port_);
        connectLayout->addWidget(label("ВЕБ-РЕДАКТОР"));
        webUrl_ = new QLineEdit(QString("http://127.0.0.1:%1/").arg(defaultWebPort));
        webUrl_->setToolTip("Адрес веб-редактора локального сервера.");
        webUrl_->setMinimumWidth(160);
        connectLayout->addWidget(webUrl_, 1);
        connection_ = new QPushButton("ПОДКЛЮЧИТЬСЯ");
        connection_->setObjectName("primary");
        connectLayout->addWidget(connection_);
        outer->addWidget(connectPanel);

        auto* tabs = new QTabWidget;
        tabs->setDocumentMode(true);
        auto* calculation = new QWidget;
        tabs->addTab(calculation, "Серверный расчёт");
        chat_ = new Chat([this](const QJsonObject& packet) { send(packet); });
        tabs->addTab(chat_, "Чат");
        tabs->addTab(makeLocalPlot(), "Локальный график");
        outer->addWidget(tabs, 1);

        auto* content = new QHBoxLayout(calculation);
        content->setSpacing(16);
        auto* sidebar = new QGroupBox("Расчёт");
        sidebar->setMinimumWidth(300);
        auto* controls = new QVBoxLayout(sidebar);
        controls->setSpacing(8);

        auto* scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* settings = new QWidget;
        auto* settingsLayout = new QVBoxLayout(settings);
        settingsLayout->setContentsMargins(0, 0, 6, 0);
        settingsLayout->setSpacing(8);
        settingsLayout->setSizeConstraint(QLayout::SetMinimumSize);
        scroll->setWidget(settings);
        controls->addWidget(scroll, 1);

        function_ = new QComboBox(settings);
        function_->addItem("Подключитесь к серверу", "");
        settingsLayout->addWidget(label("БИБЛИОТЕКА"));
        function_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        function_->setMinimumContentsLength(18);
        function_->setMaxVisibleItems(8);
        settingsLayout->addWidget(function_);
        newFunction_ = new QPushButton("+  НОВАЯ ФУНКЦИЯ");
        editFunction_ = new QPushButton("ИЗМЕНИТЬ ФУНКЦИЮ");
        newFunction_->setObjectName("secondary");
        editFunction_->setObjectName("secondary");
        settingsLayout->addWidget(newFunction_);
        settingsLayout->addWidget(editFunction_);
        settingsLayout->addSpacing(6);
        xMin_ = makeDouble(-8, -1000, 1000, 1);
        xMax_ = makeDouble(8, -1000, 1000, 1);
        amplitude_ = makeDouble(1, -1000, 1000, 2);
        duration_ = makeDouble(8, 0, 10000, 2);
        step_ = makeDouble(0.2, 0.01, 10000, 2);
        interval_ = new QSpinBox;
        interval_->setRange(20, 60000);
        interval_->setValue(160);
        interval_->setSuffix(" мс");
        auto* parameters = new QGridLayout;
        parameters->setColumnStretch(0, 1);
        parameters->setColumnStretch(1, 1);
        addField(parameters, 0, 0, "X: ОТ", xMin_);
        addField(parameters, 0, 1, "X: ДО", xMax_);
        addField(parameters, 1, 0, "АМПЛИТУДА A", amplitude_);
        addField(parameters, 1, 1, "ВРЕМЯ: ДО T", duration_);
        addField(parameters, 2, 0, "ШАГ ΔT", step_);
        addField(parameters, 2, 1, "ИНТЕРВАЛ", interval_);
        settingsLayout->addLayout(parameters);
        settingsLayout->addStretch();
        start_ = new QPushButton("▶  НАЧАТЬ РАСЧЁТ");
        start_->setObjectName("primary");
        pause_ = new QPushButton("Ⅱ  ПАУЗА");
        pause_->setObjectName("secondary");
        start_->setEnabled(false);
        pause_->setEnabled(false);
        controls->addWidget(start_);
        controls->addWidget(pause_);
        for (auto* button : {newFunction_, editFunction_, start_, pause_})
            button->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        scroll->setMinimumWidth(settings->minimumSizeHint().width() +
                                scroll->style()->pixelMetric(QStyle::PM_ScrollBarExtent));
        content->addWidget(sidebar);

        auto* workspace = new QVBoxLayout;
        auto* graphPanel = new QGroupBox("График");
        auto* graphLayout = new QVBoxLayout(graphPanel);
        graph_ = new Graph("ОЖИДАНИЕ ДАННЫХ ОТ СЕРВЕРА");
        graphLayout->addWidget(graph_, 1);
        auto* details = new QHBoxLayout;
        frameLabel_ = new QLabel("КАДР: —");
        timeLabel_ = new QLabel("t = —");
        details->addWidget(frameLabel_);
        details->addStretch();
        details->addWidget(timeLabel_);
        graphLayout->addLayout(details);
        slider_ = new QSlider(Qt::Horizontal);
        slider_->setRange(0, 0);
        slider_->setEnabled(false);
        graphLayout->addWidget(slider_);
        workspace->addWidget(graphPanel, 3);
        auto* consolePanel = new QGroupBox("Логи");
        auto* consoleLayout = new QVBoxLayout(consolePanel);
        console_ = new QTextEdit;
        console_->setReadOnly(true);
        console_->setMaximumHeight(155);
        consoleLayout->addWidget(console_);
        workspace->addWidget(consolePanel, 1);
        content->addLayout(workspace, 1);

        socket_ = new QTcpSocket(this);
        socket_->setProxy(QNetworkProxy::NoProxy);
        connect(connection_, &QPushButton::clicked, this, [this] { toggleConnection(); });
        connect(newFunction_, &QPushButton::clicked, this, [this] { openFunctionEditor(QString()); });
        connect(editFunction_, &QPushButton::clicked, this, [this] {
            openFunctionEditor(function_->currentData().toString());
        });
        connect(function_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int){ updateButtons(); });
        connect(start_, &QPushButton::clicked, this, [this] { toggleRun(); });
        connect(pause_, &QPushButton::clicked, this, [this] { togglePause(); });
        connect(slider_, &QSlider::valueChanged, this, [this](int index) { displayFrame(index); });
        connect(socket_, &QTcpSocket::connected, this, [this] {
            log("Соединение установлено");
            connection_->setText("ОТКЛЮЧИТЬСЯ");
            indicator_->setText("●  ONLINE");
            indicator_->setStyleSheet("color:#46e0c5");
            host_->setEnabled(false); port_->setEnabled(false);
            send({{"type", "chat_join"}});
            updateButtons();
        });
        connect(socket_, &QTcpSocket::disconnected, this, [this] {
            running_ = false; paused_ = false; waiting_ = false;
            pending_.clear();
            chat_->reset();
            function_->clear();
            function_->addItem("Нет соединения", "");
            log("Соединение закрыто");
            connection_->setText("ПОДКЛЮЧИТЬСЯ");
            indicator_->setText("●  OFFLINE");
            indicator_->setStyleSheet("color:#f7a6a6");
            host_->setEnabled(true); port_->setEnabled(true);
            updateButtons();
        });
        connect(socket_, &QTcpSocket::stateChanged, this, [this](QAbstractSocket::SocketState state) {
            if (state == QAbstractSocket::HostLookupState || state == QAbstractSocket::ConnectingState)
                connection_->setText("ОТМЕНИТЬ");
            else if (state == QAbstractSocket::UnconnectedState)
                connection_->setText("ПОДКЛЮЧИТЬСЯ");
        });
        connect(socket_, &QTcpSocket::readyRead, this, [this] { receive(); });
        connect(socket_, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
            log("Ошибка сети: " + socket_->errorString());
        });
        updateButtons();
        log("Приложение готово. Укажите IP сервера и нажмите «Подключиться».");
    }

    ~MainWindow() override {
        // Disconnect handlers before the widget tree starts to be destroyed.
        disconnect(socket_, nullptr, this, nullptr);
        socket_->abort();
    }

private:
    QTcpSocket* socket_ = nullptr;
    Chat* chat_ = nullptr;
    QLineEdit *host_ = nullptr, *webUrl_ = nullptr;
    QSpinBox* port_ = nullptr;
    QDoubleSpinBox *xMin_ = nullptr, *xMax_ = nullptr, *amplitude_ = nullptr, *duration_ = nullptr, *step_ = nullptr;
    QSpinBox* interval_ = nullptr;
    QComboBox* function_ = nullptr;
    QPushButton *newFunction_ = nullptr, *editFunction_ = nullptr;
    QPushButton *connection_ = nullptr, *start_ = nullptr, *pause_ = nullptr;
    QLabel *indicator_ = nullptr, *frameLabel_ = nullptr, *timeLabel_ = nullptr;
    QSlider* slider_ = nullptr;
    QTextEdit* console_ = nullptr;
    Graph* graph_ = nullptr;
    QVector<Frame> frames_;
    QByteArray pending_;
    bool running_ = false, paused_ = false, waiting_ = false;

    static QDoubleSpinBox* makeDouble(double value, double minimum, double maximum, int decimals) {
        auto* edit = new QDoubleSpinBox;
        edit->setRange(minimum, maximum);
        edit->setDecimals(decimals);
        edit->setValue(value);
        return edit;
    }
    static void addField(QGridLayout* layout, int row, int column, const QString& name, QWidget* field) {
        auto* title = label(name);
        title->setBuddy(field);
        layout->addWidget(title, row * 2, column);
        layout->addWidget(field, row * 2 + 1, column);
    }
    QWidget* makeLocalPlot() {
        auto* page = new QWidget;
        auto* layout = new QVBoxLayout(page);
        auto* panel = new QGroupBox("Параметры графика");
        auto* form = new QGridLayout(panel);
        auto* formula = new QLineEdit("sin(x)");
        formula->setMaxLength(200);
        auto* left = makeDouble(-3, -1000000, 1000000, 6);
        auto* right = makeDouble(18, -1000000, 1000000, 6);
        auto* draw = new QPushButton("ПОСТРОИТЬ");
        draw->setObjectName("primary");
        form->addWidget(label("f(x)"), 0, 0);
        form->addWidget(label("X: ОТ"), 0, 1);
        form->addWidget(label("X: ДО"), 0, 2);
        form->addWidget(formula, 1, 0);
        form->addWidget(left, 1, 1);
        form->addWidget(right, 1, 2);
        form->addWidget(draw, 1, 3);
        form->setColumnStretch(0, 1);
        auto* status = new QLabel;
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        auto* graph = new Graph("ВВЕДИТЕ ФОРМУЛУ И ПОСТРОЙТЕ ГРАФИК");
        layout->addWidget(panel);
        layout->addWidget(graph, 1);
        layout->addWidget(status);
        const auto plot = [formula, left, right, status, graph] {
            Frame frame;
            frame.xMin = left->value();
            frame.xMax = right->value();
            if (frame.xMin >= frame.xMax) {
                status->setText("Левая граница должна быть меньше правой.");
                return;
            }
            Expression expression;
            QString error;
            if (!expression.compile(formula->text(), error, false)) {
                status->setText(error);
                return;
            }
            constexpr int samples = 1401;
            double low = std::numeric_limits<double>::infinity();
            double high = -low;
            frame.values.reserve(samples);
            for (int i = 0; i < samples; ++i) {
                const double x = frame.xMin + (frame.xMax - frame.xMin) * i / (samples - 1);
                const double y = expression.eval(x, 0, 1);
                frame.values.append(y);
                if (std::isfinite(y)) {
                    low = std::min(low, y);
                    high = std::max(high, y);
                }
            }
            if (!std::isfinite(low)) {
                status->setText("На заданном отрезке нет точек с конечным значением f(x).");
                return;
            }
            // Разрыв между узлами виден по скачку через полюс между разными знаками.
            for (int i = 1; i < samples; ++i) {
                const double before = frame.values.at(i - 1);
                const double after = frame.values.at(i);
                if (!std::isfinite(before) || !std::isfinite(after) ||
                    std::signbit(before) == std::signbit(after)) continue;
                const double x = frame.xMin + (frame.xMax - frame.xMin) * (i - 0.5) / (samples - 1);
                const double middle = expression.eval(x, 0, 1);
                if (!std::isfinite(middle) || std::abs(middle) / 2 > std::max(std::abs(before), std::abs(after)))
                    frame.values[i - 1] = NAN;
            }
            const double padding = low == high ? std::max(1.0, std::abs(low) * 0.08)
                                               : high * 0.08 - low * 0.08;
            const double max = std::numeric_limits<double>::max();
            const double yMin = std::max(-max, low - padding);
            const double yMax = std::min(max, high + padding);
            graph->setBounds(frame.xMin, frame.xMax, yMin, yMax);
            graph->setFrame(frame);
            status->setText(QString("f(x) = %1   •   x ∈ [%2; %3]")
                .arg(formula->text()).arg(frame.xMin, 0, 'g', 12).arg(frame.xMax, 0, 'g', 12));
        };
        connect(draw, &QPushButton::clicked, page, plot);
        connect(formula, &QLineEdit::returnPressed, page, plot);
        plot();
        return page;
    }
    void log(const QString& line) {
        console_->append("[" + QTime::currentTime().toString("HH:mm:ss") + "]  " + line.toHtmlEscaped());
    }
    void send(const QJsonObject& object) {
        if (socket_->state() == QAbstractSocket::ConnectedState)
            socket_->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    }
    void updateButtons() {
        const bool connected = socket_->state() == QAbstractSocket::ConnectedState;
        start_->setEnabled(connected && (running_ || (!waiting_ && function_->currentData().toString().size() > 0)));
        start_->setText(running_ ? "■  ОСТАНОВИТЬ РАСЧЁТ" : "▶  НАЧАТЬ РАСЧЁТ");
        pause_->setEnabled(connected && running_);
        pause_->setText(paused_ ? "▶  ПРОДОЛЖИТЬ" : "Ⅱ  ПАУЗА");
        function_->setEnabled(connected && !running_ && !waiting_);
        newFunction_->setEnabled(!running_ && !waiting_);
        editFunction_->setEnabled(connected && !running_ && !waiting_ &&
                                  function_->currentData(Qt::UserRole + 1).toBool());
        function_->setToolTip(function_->currentText());
        for (QWidget* field : {
                 static_cast<QWidget*>(xMin_),
                 static_cast<QWidget*>(xMax_),
                 static_cast<QWidget*>(amplitude_),
                 static_cast<QWidget*>(duration_),
                 static_cast<QWidget*>(step_),
                 static_cast<QWidget*>(interval_)
             })
            field->setEnabled(!running_ && !waiting_);
    }
    void openFunctionEditor(const QString& id) {
        QUrl url(webUrl_->text().trimmed());
        if (!url.isValid() || url.host().isEmpty() ||
            (url.scheme() != "http" && url.scheme() != "https")) {
            log("Введите полный адрес веб-редактора, включая http:// или https://.");
            return;
        }
        QUrlQuery query(url);
        query.removeAllQueryItems("function");
        if (!id.isEmpty()) query.addQueryItem("function", id);
        url.setQuery(query.isEmpty() ? QString() : query.toString());
        if (!QDesktopServices::openUrl(url))
            log("Не удалось открыть браузер. Откройте вручную: " + url.toString());
        else
            log("Веб-редактор: " + url.toString());
    }
    void toggleConnection() {
        if (socket_->state() != QAbstractSocket::UnconnectedState) {
            socket_->abort();
            return;
        }
        log("Подключение к " + host_->text().trimmed() + ":" + QString::number(port_->value()) + "...");
        socket_->connectToHost(host_->text().trimmed(), static_cast<quint16>(port_->value()));
    }
    void toggleRun() {
        if (running_) {
            send({{"type", "stop"}});
            log("Отправлена команда остановки.");
            return;
        }
        if (xMin_->value() >= xMax_->value()) { log("Ошибка: X_от должен быть меньше X_до."); return; }
        if (duration_->value() / step_->value() > 2000) { log("Ошибка: не более 2001 контрольной точки."); return; }
        frames_.clear();
        slider_->setRange(0, 0);
        slider_->setEnabled(false);
        graph_->clear();
        graph_->setView(xMin_->value(), xMax_->value(), amplitude_->value());
        frameLabel_->setText("КАДР: —"); timeLabel_->setText("t = —");
        waiting_ = true;
        send({{"type", "start"}, {"function", function_->currentData().toString()},
              {"xMin", xMin_->value()}, {"xMax", xMax_->value()},
              {"amplitude", amplitude_->value()}, {"duration", duration_->value()},
              {"timeStep", step_->value()}, {"intervalMs", interval_->value()}});
        log("Запрос на запуск расчёта отправлен.");
        updateButtons();
    }
    void togglePause() {
        if (!running_) return;
        send({{"type", paused_ ? "resume" : "pause"}});
    }
    void receive() {
        pending_ += socket_->readAll();
        if (pending_.size() > 8 * 1024 * 1024) { log("Слишком большой пакет. Соединение закрыто."); socket_->abort(); return; }
        for (;;) {
            const int pos = pending_.indexOf('\n');
            if (pos < 0) break;
            const QByteArray line = pending_.left(pos);
            pending_.remove(0, pos + 1);
            const QJsonDocument document = QJsonDocument::fromJson(line);
            if (document.isObject()) process(document.object());
        }
    }
    void process(const QJsonObject& object) {
        const QString type = object.value("type").toString();
        if (type.startsWith("chat_")) {
            chat_->process(object);
            return;
        }
        if (type == "functions") {
            QString selected = function_->currentData().toString();
            if (!selected.isEmpty() && selected == object.value("replacedId").toString())
                selected = object.value("newId").toString();
            const QSignalBlocker blocker(function_);
            const auto items = object.value("items").toArray();
            function_->clear();
            for (const auto& item : items) {
                const auto entry = item.toObject();
                function_->addItem(entry.value("name").toString(), entry.value("id").toString());
                function_->setItemData(function_->count() - 1, entry.value("editable").toBool(), Qt::UserRole + 1);
            }
            if (items.isEmpty()) function_->addItem("Нет загруженных DLL", "");
            const int previous = function_->findData(selected);
            if (previous >= 0) function_->setCurrentIndex(previous);
            updateButtons();
            log(QString("Сервер предоставил функций: %1").arg(items.size()));
        } else if (type == "started") {
            waiting_ = false;
            running_ = true;
            paused_ = false;
            log("Расчёт начат: " + object.value("function").toString() +
                QString("; ожидается кадров: %1").arg(object.value("total").toInt()));
        } else if (type == "state") {
            paused_ = object.value("value").toString() == "paused";
            log(paused_ ? "Расчёт приостановлен." : "Расчёт продолжен.");
        } else if (type == "frame") {
            Frame frame;
            frame.t = object.value("t").toDouble();
            frame.xMin = object.value("xMin").toDouble(-8);
            frame.xMax = object.value("xMax").toDouble(8);
            for (const auto& v : object.value("values").toArray()) frame.values.append(v.toDouble(NAN));
            if (frame.values.size() < 2) return;
            const bool followLatest = frames_.isEmpty() || slider_->value() == frames_.size() - 1;
            graph_->includeValues(frame);
            frames_.append(std::move(frame));
            slider_->setEnabled(true);
            const QSignalBlocker blocker(slider_);
            slider_->setMaximum(frames_.size() - 1);
            if (followLatest) slider_->setValue(frames_.size() - 1);
            displayFrame(slider_->value());
            log(QString("EMIT %1  /  t = %2 с").arg(frames_.size()).arg(frames_.last().t, 0, 'f', 2));
        } else if (type == "finished") {
            running_ = false; paused_ = false; waiting_ = false;
            log(object.value("reason").toString() == "completed" ? "Расчёт завершён сервером." : "Расчёт остановлен.");
        } else if (type == "error") {
            waiting_ = false;
            log("СЕРВЕР: " + object.value("message").toString());
        }
        updateButtons();
    }
    void displayFrame(int index) {
        if (index < 0 || index >= frames_.size()) return;
        graph_->setFrame(frames_.at(index));
        frameLabel_->setText(QString("КАДР: %1 / %2").arg(index + 1).arg(frames_.size()));
        timeLabel_->setText(QString("t = %1 с  •  x ∈ [%2; %3]")
            .arg(frames_.at(index).t, 0, 'f', 2)
            .arg(frames_.at(index).xMin, 0, 'f', 1)
            .arg(frames_.at(index).xMax, 0, 'f', 1));
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    app.setFont(QFont("Consolas", 10));
    app.setStyleSheet(R"(
        QWidget { background:#0d2342; color:#d7eaff; font-family:'Consolas','Courier New',monospace; }
        QMainWindow { background:#0a1932; }
        QLabel#brand { font-size:25px; font-weight:bold; letter-spacing:2px; }
        QLabel#indicator { color:#f7a6a6; font-weight:bold; }
        QLabel { background:transparent; }
        QLabel#fieldLabel { color:#86a9ca; font-size:10px; font-weight:bold; }
        QLabel#hint { color:#547899; font-size:10px; }
        QTabBar::tab { background:#102c51; color:#a3c3df; padding:10px 18px; border:1px solid #31577d; }
        QTabBar::tab:selected { color:#46cce8; border-bottom:2px solid #46cce8; }
        QFrame#panel, QGroupBox { background:#102c51; border:1px solid #31577d; border-radius:7px; }
        QGroupBox { margin-top:17px; padding:13px 10px 10px; font-weight:bold; color:#46cce8; }
        QGroupBox::title { subcontrol-origin:margin; left:14px; padding:0 6px; }
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { background:#071b35; color:#eff7ff;
            border:1px solid #3b658b; border-radius:3px; padding:7px; min-height:20px; }
        QPushButton { padding:7px 12px; border-radius:4px; font-weight:bold; min-height:20px; }
        QPushButton#primary { color:#071c34; background:#42d0ee; border:1px solid #7cf0fa; }
        QPushButton#primary:hover { background:#7aeaff; }
        QPushButton#secondary { color:#b6e9ff; background:#173d65; border:1px solid #4683a7; }
        QPushButton#secondary:hover { background:#20547e; }
        QPushButton#primary:disabled, QPushButton#secondary:disabled { background:#233a53; color:#66809b; border:1px solid #35506e; }
        QTextEdit, QListWidget { background:#071b35; color:#9dd5ed; border:1px solid #274e73; padding:7px; }
        QSlider::groove:horizontal { height:7px; background:#284a6d; border-radius:3px; }
        QSlider::sub-page:horizontal { background:#25aecb; border-radius:3px; }
        QSlider::handle:horizontal { background:#c4f8ff; width:15px; margin:-5px 0; border-radius:3px; }
        QStatusBar { color:#8fadc9; }
    )");
    MainWindow window;
    window.show();
    return app.exec();
}
