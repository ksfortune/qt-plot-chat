#include <QCoreApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTextStream>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <list>
#include <memory>
#include "../common/expression.h"
#include "webserver.h"
#include "../common/connection.h"


using NameFunction = const char* (*)();
using EvaluateFunction = double (*)(double, double, double);

struct FunctionPlugin {
    QString id, title, symbol, path, replaces;
    bool active = true;
    std::unique_ptr<QLibrary> library;
    EvaluateFunction evaluate = nullptr;
};

static QJsonObject functionList(const std::list<FunctionPlugin>& plugins);

static void sendJson(QTcpSocket* socket, const QJsonObject& object) {
    if (socket && socket->state() == QAbstractSocket::ConnectedState)
        socket->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
}


// Здесь хранятся имена всех пользователей, которые вошли в чат.
struct ChatUser { QString id, name; };
static QHash<QTcpSocket*, ChatUser> chatUsers;
static quint64 nextGuest = 0;
// История общего чата хранится в памяти до остановки сервера.
static QJsonArray publicChatHistory;

static QFile serverLogFile;

// Записывает важные события сервера в server.log с датой и временем.
static void writeServerLog(const QString& event)
{
    if (!serverLogFile.isOpen()) return;

    QTextStream stream(&serverLogFile);
    stream << QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss")
           << " | " << event << '\n';
    stream.flush(); // Сразу сохраняем запись на диск.
}

static void sendUserList() {
    QJsonArray users;
    QList<ChatUser> sorted = chatUsers.values();
    std::sort(sorted.begin(), sorted.end(), [](const ChatUser& a, const ChatUser& b) {
        return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
    });
    for (const auto& user : sorted)
        users.append(QJsonObject{{"id", user.id}, {"name", user.name}});
    const QJsonObject packet{{"type", "chat_users"}, {"users", users}};
    for (auto it = chatUsers.cbegin(); it != chatUsers.cend(); ++it) sendJson(it.key(), packet);
}

static void broadcastChat(const QJsonObject& packet) {
    for (auto it = chatUsers.cbegin(); it != chatUsers.cend(); ++it) sendJson(it.key(), packet);
}

class CalculationSession : public QObject {
public:
    CalculationSession(QTcpSocket* socket, const std::list<FunctionPlugin>& plugins)
        : QObject(socket), socket_(socket), plugins_(plugins) {
        connect(&timer_, &QTimer::timeout, this, [this] { emitFrame(); });
        connect(socket_, &QTcpSocket::readyRead, this, [this] { readRequests(); });
        connect(socket_, &QTcpSocket::disconnected, this, [this] {
            timer_.stop();
            // При отключении удаляем пользователя из чата и обновляем список онлайн.
            const ChatUser leaving = chatUsers.take(socket_);
            if (!leaving.id.isEmpty()) {
                writeServerLog("Пользователь вышел из чата: " + leaving.name);
                broadcastChat({{"type", "chat_notice"}, {"text", leaving.name + " вышел(ла) из чата."}});
                sendUserList();
            }
            writeServerLog("TCP-клиент отключился: " + socket_->peerAddress().toString());
            socket_->deleteLater();
        });
        sendJson(socket_, functionList(plugins_));
    }

private:
    QTcpSocket* socket_;
    const std::list<FunctionPlugin>& plugins_;
    QTimer timer_;
    QByteArray pending_;
    const FunctionPlugin* selected_ = nullptr;
    Expression custom_;
    bool useCustom_ = false;
    QString customTitle_;
    double xMin_ = -8, xMax_ = 8, amplitude_ = 1, timeStep_ = 0.2, duration_ = 8;
    int index_ = 0, total_ = 0;
    bool running_ = false, paused_ = false;

    void replyError(const QString& message) { sendJson(socket_, {{"type", "error"}, {"message", message}}); }
    void finish(const QString& reason) {
        timer_.stop();
        if (!running_) return;
        running_ = false;
        paused_ = false;
        writeServerLog(QString("Расчёт завершён (%1), кадров: %2").arg(reason).arg(index_));
        sendJson(socket_, {{"type", "finished"}, {"reason", reason}, {"frames", index_}});
    }
    void readRequests() {
        pending_ += socket_->readAll();
        if (pending_.size() > 1024 * 1024) { socket_->disconnectFromHost(); return; }
        while (true) {
            const int pos = pending_.indexOf('\n');
            if (pos < 0) return;
            const QByteArray line = pending_.left(pos);
            pending_.remove(0, pos + 1);
            QJsonParseError parseError;
            const auto doc = QJsonDocument::fromJson(line, &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                replyError("Неверный JSON-запрос");
                continue;
            }
            process(doc.object());
        }
    }
    void process(const QJsonObject& obj) {
        const QString command = obj.value("type").toString();

        // Пользователь регистрируется в чате или меняет отображаемое имя.
        if (command == "chat_join" || command == "chat_rename") {
            const ChatUser previous = chatUsers.value(socket_);
            const bool wasJoined = !previous.id.isEmpty();
            if (command == "chat_rename" && !wasJoined) return;
            QString name = obj.value("name").toString().trimmed();
            name = name.left(24);
            const auto taken = [this](const QString& candidate) {
                for (auto it = chatUsers.cbegin(); it != chatUsers.cend(); ++it)
                    if (it.key() != socket_ && it.value().name.compare(candidate, Qt::CaseInsensitive) == 0)
                        return true;
                return false;
            };
            if (command == "chat_join" && !obj.contains("name")) {
                name = previous.name;
                if (!wasJoined) {
                    do { name = QString("Гость %1").arg(++nextGuest); } while (taken(name));
                }
            }
            if (name.isEmpty()) { sendJson(socket_, {{"type", "chat_error"}, {"message", "Введите имя."}}); return; }
            if (taken(name)) {
                sendJson(socket_, {{"type", "chat_error"}, {"message", "Это имя уже занято."}}); return;
            }
            const QString id = wasJoined ? previous.id : QUuid::createUuid().toString(QUuid::WithoutBraces);
            chatUsers.insert(socket_, {id, name});
            if (!wasJoined)
                writeServerLog("Вход в чат: " + name + " (" + socket_->peerAddress().toString() + ")");
            else if (previous.name != name)
                writeServerLog("Смена имени: " + previous.name + " -> " + name);
            sendJson(socket_, {{"type", "chat_joined"}, {"id", id}, {"name", name},
                               {"history", wasJoined ? QJsonArray{} : publicChatHistory}});
            if (!wasJoined)
                broadcastChat({{"type", "chat_notice"}, {"text", name + " вошёл(ла) в чат."}});
            else if (previous.name != name)
                broadcastChat({{"type", "chat_notice"}, {"text", previous.name + " теперь " + name + "."}});
            sendUserList();
            return;
        }
        // Запрос списка участников, находящихся в чате прямо сейчас.
        if (command == "chat_users_request") { sendUserList(); return; }
        // Сообщение в общий чат получают все зарегистрированные участники.
        if (command == "chat_public") {
            if (!chatUsers.contains(socket_)) return;
            QString text = obj.value("text").toString().trimmed();
            if (text.isEmpty()) return;
            const auto sender = chatUsers.value(socket_);
            QJsonObject message{{"type", "chat_public_message"}, {"from", sender.name}, {"fromId", sender.id},
                                {"text", text.left(2000)}, {"time", QDateTime::currentDateTime().toString("HH:mm:ss")}};
            publicChatHistory.append(message);
            while (publicChatHistory.size() > 300) publicChatHistory.removeFirst();
            writeServerLog("Отправлено сообщение в общий чат; отправитель: " + sender.name);
            broadcastChat(message);
            return;
        }
        // Личное сообщение маршрутизируется только выбранному получателю и отправителю.
        if (command == "chat_private") {
            if (!chatUsers.contains(socket_)) return;
            QString to = obj.value("to").toString();
            const QString toId = obj.value("toId").toString();
            QString text = obj.value("text").toString().trimmed();
            if (text.isEmpty()) return;
            QTcpSocket* recipient = nullptr;
            for (auto it = chatUsers.cbegin(); it != chatUsers.cend(); ++it) {
                const auto& user = it.value();
                if (toId.isEmpty() ? user.name == to : user.id == toId) {
                    recipient = it.key();
                    to = user.name;
                    break;
                }
            }
            if (!recipient) { sendJson(socket_, {{"type", "chat_error"}, {"message", "Получатель больше не в сети."}}); return; }
            const auto sender = chatUsers.value(socket_);
            QJsonObject message{{"type", "chat_private_message"}, {"from", sender.name}, {"fromId", sender.id},
                                {"to", to}, {"text", text.left(2000)},
                                {"time", QDateTime::currentDateTime().toString("HH:mm:ss")}};
            writeServerLog("Отправлено личное сообщение: " + sender.name + " -> " + to);
            sendJson(socket_, message);
            if (recipient != socket_) sendJson(recipient, message);
            return;
        }

        if (command == "stop") { writeServerLog("Остановка расчёта по запросу клиента"); finish("stopped"); return; }
        if (command == "pause") {
            if (running_ && !paused_) {
                paused_ = true;
                timer_.stop();
                writeServerLog("Расчёт поставлен на паузу");
                sendJson(socket_, {{"type", "state"}, {"value", "paused"}});
            }
            return;
        }
        if (command == "resume") {
            if (running_ && paused_) {
                paused_ = false;
                timer_.start();
                writeServerLog("Расчёт продолжен");
                sendJson(socket_, {{"type", "state"}, {"value", "running"}});
            }
            return;
        }
        if (command == "list") {
            sendJson(socket_, functionList(plugins_));
            return;
        }
        if (command != "start") { replyError("Неизвестная команда"); return; }
        if (running_) { replyError("Расчёт уже запущен"); return; }
        const QString id = obj.value("function").toString();
        selected_ = nullptr;
        useCustom_ = id == "custom";
        if (useCustom_) {
            const QString formula = obj.value("expression").toString();
            QString error;
            if (!custom_.compile(formula, error)) {
                replyError("Ошибка в формуле: " + error); return;
            }
            customTitle_ = "Своя функция: " + formula;
        } else {
            for (const auto& plugin : plugins_)
                if (plugin.active && plugin.id == id) { selected_ = &plugin; break; }
            if (!selected_) { replyError("Функция не найдена на сервере"); return; }
        }
        auto getNumber = [&obj](const char* key) -> double {
            const auto value = obj.value(QLatin1String(key));
            return value.isDouble() ? value.toDouble() : NAN;
        };
        const double x1 = getNumber("xMin"), x2 = getNumber("xMax");
        const double a = getNumber("amplitude"), dt = getNumber("timeStep");
        const double duration = getNumber("duration");
        const double intervalDouble = getNumber("intervalMs");
        if (!std::isfinite(x1) || !std::isfinite(x2) || !std::isfinite(a) ||
            !std::isfinite(dt) || !std::isfinite(duration) || !std::isfinite(intervalDouble) ||
            x1 >= x2 || x2 - x1 > 10000 || std::abs(a) > 10000 ||
            dt <= 0 || duration < 0 || duration > 10000 || intervalDouble < 20 ||
            intervalDouble > 60000 || std::floor(duration / dt) > 2000) {
            replyError("Некорректные параметры (максимум 2001 кадр)");
            return;
        }
        xMin_ = x1; xMax_ = x2; amplitude_ = a; timeStep_ = dt; duration_ = duration;
        total_ = static_cast<int>(std::floor(duration_ / timeStep_ + 1e-9)) + 1;
        index_ = 0; running_ = true; paused_ = false;
        timer_.setInterval(static_cast<int>(intervalDouble));
        const QString title = useCustom_ ? customTitle_ : selected_->title;
        writeServerLog("Начат расчёт: " + title);
        sendJson(socket_, {{"type", "started"}, {"total", total_}, {"function", title}});
        emitFrame();
        if (running_) timer_.start();
    }
    void emitFrame() {
        if (!running_ || paused_ || (!selected_ && !useCustom_)) return;
        const double t = index_ * timeStep_;
        QJsonArray points;
        constexpr int samples = 180;
        for (int i = 0; i < samples; ++i) {
            const double x = xMin_ + (xMax_ - xMin_) * i / (samples - 1);
            const double y = useCustom_ ? custom_.eval(x, t, amplitude_) : selected_->evaluate(x, t, amplitude_);
            points.append(std::isfinite(y) ? QJsonValue(y) : QJsonValue(QJsonValue::Null));
        }
        sendJson(socket_, {{"type", "frame"}, {"index", index_}, {"t", t},
                           {"xMin", xMin_}, {"xMax", xMax_}, {"values", points}});
        ++index_;
        if (index_ >= total_) finish("completed");
    }
};

static bool loadPlugin(const QString& path, std::list<FunctionPlugin>& plugins, QString& error) {
    const QFileInfo file(path);
    for (const auto& loaded : plugins)
        if (loaded.id == file.completeBaseName()) { error = "Уже загружена: " + loaded.id; return false; }
    auto library = std::make_unique<QLibrary>(file.absoluteFilePath());
    if (!library->load()) { error = library->errorString(); return false; }
    const auto reject = [&](const QString& message) {
        error = message;
        library->unload();
        return false;
    };
    auto name = reinterpret_cast<NameFunction>(library->resolve("function_name"));
    auto symbol = reinterpret_cast<NameFunction>(library->resolve("function_symbol"));
    if (!name || !symbol) return reject("Нет function_name/function_symbol");
    const QString exportedSymbol = QString::fromUtf8(symbol());
    if (!QRegularExpression("^[A-Za-z_][A-Za-z0-9_]{0,80}$").match(exportedSymbol).hasMatch()) {
        return reject("Некорректное имя экспортируемой функции");
    }
    auto fn = reinterpret_cast<EvaluateFunction>(library->resolve(exportedSymbol.toLatin1().constData()));
    if (!fn) return reject("Нет экспортируемой функции: " + exportedSymbol);
    FunctionPlugin plugin;
    plugin.path = file.absoluteFilePath();
    plugin.id = file.completeBaseName();
    plugin.title = QString::fromUtf8(name());
    QString author = "Ксения";
    if (file.completeBaseName().startsWith("upload_")) {
        QFile meta(QCoreApplication::applicationDirPath()+"/sources/"+file.completeBaseName()+".json");
        if (meta.open(QIODevice::ReadOnly)) {
            const QJsonObject data = QJsonDocument::fromJson(meta.readAll()).object();
            plugin.replaces = data.value("replaces").toString();
            if (!data.value("surname").toString().trimmed().isEmpty())
                author = data.value("surname").toString().trimmed();
            if (!data.value("title").toString().trimmed().isEmpty())
                plugin.title = data.value("title").toString().trimmed();
        }
    }
    plugin.title = author + " — " + plugin.title;
    plugin.symbol = exportedSymbol;
    plugin.evaluate = fn;
    plugin.library = std::move(library);
    qInfo() << "Loaded" << plugin.id << ":" << plugin.title << "symbol:" << plugin.symbol;
    plugins.push_back(std::move(plugin));
    return true;
}

static QJsonObject functionList(const std::list<FunctionPlugin>& plugins) {
    QJsonArray items;
    for (const auto& plugin : plugins) {
        if (!plugin.active) continue;
        const bool editable = plugin.id.startsWith("upload_") &&
            QFile::exists(QCoreApplication::applicationDirPath() + "/sources/" + plugin.id + ".cpp");
        items.append(QJsonObject{{"id", plugin.id}, {"name", plugin.title}, {"editable", editable}});
    }
    return QJsonObject{{"type","functions"},{"items",items}};
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription("RetroWave");
    parser.addHelpOption();
    parser.addPositionalArgument("tcp-port", "Порт чата и расчёта", "[tcp-port]");
    parser.addPositionalArgument("web-port", "Порт веб-редактора", "[web-port]");
    const QCommandLineOption bindOption("web-bind", "IP для HTTPS", "ip", defaultServerHost);
    const QCommandLineOption certOption("web-cert", "Сертификат или цепочка сертификатов в PEM", "file");
    const QCommandLineOption keyOption("web-key", "Закрытый ключ RSA в PEM", "file");
    const QCommandLineOption passwordOption("web-password-file", "Файл пароля пользователя editor", "file");
    parser.addOptions({bindOption, certOption, keyOption, passwordOption});
    parser.process(app);
    const auto arguments = parser.positionalArguments();
    bool tcpOk = true, webOk = true;
    const quint16 port = arguments.isEmpty() ? defaultChatPort : arguments.at(0).toUShort(&tcpOk);
    const quint16 webPort = arguments.size() < 2 ? defaultWebPort : arguments.at(1).toUShort(&webOk);
    if (!tcpOk || !webOk || port == 0 || webPort == 0 || arguments.size() > 2) {
        qCritical() << "Некорректные номера портов. Используйте --help.";
        return 1;
    }
    const bool directWeb = parser.isSet(certOption) || parser.isSet(keyOption) ||
                           parser.isSet(passwordOption) || parser.isSet(bindOption);
    QHostAddress webAddress(QHostAddress::LocalHost);
    QSslConfiguration tls;
    QByteArray password;
    if (directWeb) {
        QFile keyFile(parser.value(keyOption));
        QFile passwordFile(parser.value(passwordOption));
        const auto certs = QSslCertificate::fromPath(parser.value(certOption), QSsl::Pem);
        if (!QSslSocket::supportsSsl() || certs.isEmpty() || !keyFile.open(QIODevice::ReadOnly) ||
            !passwordFile.open(QIODevice::ReadOnly) || !webAddress.setAddress(parser.value(bindOption))) {
            qCritical() << "Для HTTPS укажите действительный IP, сертификат, RSA-ключ и файл пароля. Используйте --help.";
            return 1;
        }
        const QSslKey key(&keyFile, QSsl::Rsa);
        password = passwordFile.read(257).trimmed();
        if (key.isNull() || password.size() < 20 || password.size() > 256 ||
            !QRegularExpression("^[!-~]+$").match(QString::fromLatin1(password)).hasMatch()) {
            qCritical() << "Нужен ключ RSA в PEM и пароль длиной 20–256 печатных символов ASCII без пробелов.";
            return 1;
        }
        tls = QSslConfiguration::defaultConfiguration();
        tls.setLocalCertificateChain(certs);
        tls.setPrivateKey(key);
        tls.setProtocol(QSsl::TlsV1_2OrLater);
    }
    std::list<FunctionPlugin> plugins;
    const QDir folder(QCoreApplication::applicationDirPath() + "/plugins");
    QDir().mkpath(folder.absolutePath());
    const auto files = folder.entryInfoList({"*.so", "*.dll", "*.dylib"}, QDir::Files);
    for (const QFileInfo& file : files) {
        QString error;
        if (!loadPlugin(file.absoluteFilePath(), plugins, error))
            qWarning() << "Skipping plugin" << file.fileName() << error;
    }
    // Windows may keep a replaced DLL locked while the process uses it.
    for (const auto& plugin : plugins)
        for (auto& old : plugins)
            if (old.id == plugin.replaces) old.active = false;

    // Создаём папку logs рядом с серверным .exe и открываем журнал на дозапись.
    const QString logDirectory = QCoreApplication::applicationDirPath() + "/logs";
    QDir().mkpath(logDirectory);
    serverLogFile.setFileName(logDirectory + "/server.log");
    if (serverLogFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        writeServerLog("========== Сервер запущен; порт " + QString::number(port) + " ==========");
    else
        qWarning() << "Не удалось открыть файл журнала:" << serverLogFile.fileName();

    QTcpServer server;
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (server.hasPendingConnections()) {
            QTcpSocket* socket = server.nextPendingConnection();
            qInfo() << "Client:" << socket->peerAddress().toString();
            writeServerLog("TCP-подключение: " + socket->peerAddress().toString());
            new CalculationSession(socket, plugins);
        }
    });
    if (!server.listen(QHostAddress::LocalHost, port)) {
        qCritical() << "Listen failed:" << server.errorString();
        return 1;
    }
    UploadWebServer web(folder.absolutePath(),
        [&](const QString& filename, const QString& replaceId, QString& error) {
        if (!loadPlugin(filename, plugins, error)) return false;
        if (!replaceId.isEmpty()) {
            for (auto& old : plugins) {
                if (old.id == replaceId && old.active) {
                    old.active = false;
                    if (!QFile::remove(old.path))
                        qWarning() << "Could not remove inactive plugin:" << old.path;
                    break;
                }
            }
        }
        QJsonObject message = functionList(plugins);
        if (!replaceId.isEmpty()) {
            message.insert("replacedId", replaceId);
            message.insert("newId", QFileInfo(filename).completeBaseName());
        }
        for (auto* client : server.findChildren<QTcpSocket*>(QString(), Qt::FindDirectChildrenOnly))
            sendJson(client, message);
        writeServerLog("Новый динамический плагин: " + QFileInfo(filename).fileName());
        return true;
    }, [&]() -> QJsonArray {
        return functionList(plugins).value("items").toArray();
    }, &app);
    if (!web.listen(webAddress, webPort, tls, password)) {
        qCritical() << "Web server error:" << web.errorString();
        return 1;
    }
    QUrl webUrl;
    webUrl.setScheme(directWeb ? "https" : "http");
    webUrl.setHost(webAddress.toString());
    webUrl.setPort(web.port());
    qInfo().noquote() << "Web editor:" << webUrl.toString();
    qInfo() << "RetroWave server listening on port" << server.serverPort();
    writeServerLog("Сервер ожидает подключения на порту " + QString::number(server.serverPort()));
    qInfo() << "Plugins folder:" << folder.absolutePath() << "loaded:" << plugins.size();
    return app.exec();
}
