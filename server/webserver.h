#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <functional>
#include <memory>
#include <utility>

#if defined(Q_OS_WIN)
inline constexpr auto pluginSuffix = ".dll";
#elif defined(Q_OS_MACOS)
inline constexpr auto pluginSuffix = ".dylib";
#else
inline constexpr auto pluginSuffix = ".so";
#endif

class WebListener : public QTcpServer {
public:
    QSslConfiguration tls;

protected:
    void incomingConnection(qintptr descriptor) override {
        if (tls.isNull()) {
            QTcpServer::incomingConnection(descriptor);
            return;
        }
        auto* socket = new QSslSocket(this);
        if (!socket->setSocketDescriptor(descriptor)) {
            socket->deleteLater();
            return;
        }
        socket->setSslConfiguration(tls);
        addPendingConnection(socket);
        socket->startServerEncryption();
    }
};

class UploadWebServer : public QObject {
public:
    using OnCompiled = std::function<bool(const QString&, const QString&, QString&)>;
    using GetFunctions = std::function<QJsonArray()>;
    UploadWebServer(const QString& outputFolder, OnCompiled onCompiled,
                    GetFunctions getFunctions, QObject* parent = nullptr)
        : QObject(parent), outputFolder_(outputFolder),
          onCompiled_(std::move(onCompiled)), getFunctions_(std::move(getFunctions)) {
        connect(&listener_, &QTcpServer::newConnection, this, [this] {
            while (listener_.hasPendingConnections()) setup(listener_.nextPendingConnection());
        });
    }
    bool listen(const QHostAddress& address, quint16 port, const QSslConfiguration& tls,
                const QByteArray& password) {
        listener_.tls = tls;
        if (!tls.isNull()) authorization_ = "Basic " + ("editor:" + password).toBase64();
        return listener_.listen(address, port);
    }
    quint16 port() const { return listener_.serverPort(); }
    QString errorString() const { return listener_.errorString(); }
private:
    WebListener listener_;
    QByteArray authorization_;
    QString outputFolder_;
    OnCompiled onCompiled_;
    GetFunctions getFunctions_;
    bool busy_ = false;

    QString sourcesDir() const { return QCoreApplication::applicationDirPath() + "/sources"; }
    static bool validUploadId(const QString& id) {
        return QRegularExpression("^upload_[a-zA-Z0-9_-]{8,40}$").match(id).hasMatch();
    }
    static void respond(QTcpSocket* s, int status, const QByteArray& body, const QByteArray& type) {
        if (!s || s->state() != QAbstractSocket::ConnectedState) return;
        const QByteArray reason = status==200 ? "OK" : status==404 ? "Not Found" :
                                  status==409 ? "Conflict" : status==413 ? "Payload Too Large" :
                                  status==400 ? "Bad Request" : status==401 ? "Unauthorized" : "Server Error";
        const QByteArray challenge = status==401 ? "WWW-Authenticate: Basic realm=\"RetroWave\"\r\n" : "";
        const QByteArray headers = "HTTP/1.1 " + QByteArray::number(status) + " " + reason + "\r\n"
            "Content-Type: " + type + "\r\n"
            "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
            "Content-Security-Policy: default-src 'self'; style-src 'self' 'unsafe-inline'; script-src 'self' 'unsafe-inline'\r\n"
            + challenge + "Connection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
        s->write(headers + body);
        s->disconnectFromHost();
    }
    static void json(QTcpSocket* s, int status, const QJsonObject& obj) {
        respond(s,status,QJsonDocument(obj).toJson(QJsonDocument::Compact),"application/json; charset=utf-8");
    }
    static void result(QTcpSocket* s, int status, bool ok, const QString& message) {
        json(s,status,QJsonObject{{"ok",ok},{"message",message}});
    }
    static bool matches(const QByteArray& actual, const QByteArray& expected) {
        if (actual.size() != expected.size()) return false;
        unsigned int diff = 0;
        for (qsizetype i = 0; i < expected.size(); ++i)
            diff |= static_cast<unsigned char>(actual.at(i) ^ expected.at(i));
        return diff == 0;
    }
    void setup(QTcpSocket* s) {
        s->setParent(this);
        QTimer::singleShot(30000, s, [s] { s->abort(); });
        auto buffer=std::make_shared<QByteArray>();
        connect(s,&QTcpSocket::disconnected,s,&QObject::deleteLater);
        connect(s,&QTcpSocket::readyRead,s,[this,s,buffer] {
            *buffer += s->readAll();
            if(buffer->size()>24000) { result(s,413,false,"Слишком большой запрос"); return; }
            const int boundary=buffer->indexOf("\r\n\r\n");
            if(boundary<0) return;
            const QList<QByteArray> lines=buffer->left(boundary).split('\n');
            if(lines.isEmpty()) { result(s,400,false,"Неверный HTTP-запрос"); return; }
            const QList<QByteArray> parts=lines.first().trimmed().split(' ');
            if(parts.size()!=3 || !parts[2].startsWith("HTTP/1.")) {
                result(s,400,false,"Неверный HTTP-запрос"); return;
            }
            int length=0; bool hasLength=false, jsonContent=false;
            QByteArray host, origin, authorization;
            for(const QByteArray& raw : lines) {
                const QByteArray line=raw.trimmed();
                if(line.toLower().startsWith("content-length:")) {
                    bool valid=false;
                    length=line.mid(15).trimmed().toInt(&valid);
                    if(!valid || length<0 || length>20000) {
                        result(s,413,false,"Недопустимый размер"); return;
                    }
                    hasLength=true;
                }
                if(line.toLower().startsWith("content-type:")) {
                    const auto type = line.mid(13).split(';').first().trimmed().toLower();
                    jsonContent = type == "application/json";
                }
                if(line.toLower().startsWith("host:")) host=line.mid(5).trimmed();
                if(line.toLower().startsWith("origin:")) origin=line.mid(7).trimmed();
                if(line.toLower().startsWith("authorization:")) authorization=line.mid(14).trimmed();
            }
            const bool protectedEditor = !authorization_.isEmpty();
            const QByteArray prefix = protectedEditor ? "https://" : "http://";
            const QUrl browserUrl=QUrl::fromEncoded(prefix+host);
            if (!browserUrl.isValid() || browserUrl.host().isEmpty() ||
                (!protectedEditor && browserUrl.host()!="127.0.0.1" && browserUrl.host()!="localhost") ||
                (!origin.isEmpty() && origin!=prefix+host)) {
                result(s,400,false,"Запрос с другого сайта запрещён"); return;
            }
            if (protectedEditor && !matches(authorization,authorization_)) {
                result(s,401,false,"Введите логин editor и пароль веб-редактора"); return;
            }
            const QByteArray method=parts[0];
            const QUrl url=QUrl::fromEncoded(parts[1]);
            const QString path=url.path();
            if(method=="GET") {
                if(path=="/") {
                    QFile html(QCoreApplication::applicationDirPath()+"/web/index.html");
                    if(!html.open(QIODevice::ReadOnly)) { result(s,500,false,"HTML не найден"); return; }
                    respond(s,200,html.readAll(),"text/html; charset=utf-8");
                } else if(path=="/api/functions") {
                    json(s,200,QJsonObject{{"ok",true},{"functions",getFunctions_()}});
                } else if(path=="/api/source") {
                    const QString id=QUrlQuery(url).queryItemValue("id");
                    if(!validUploadId(id)) { result(s,400,false,"Исходник системного плагина не редактируется"); return; }
                    bool active=false;
                    for(const auto& v:getFunctions_())
                        if(v.toObject().value("id").toString()==id && v.toObject().value("editable").toBool()) active=true;
                    if(!active) { result(s,404,false,"Функция не найдена"); return; }
                    QFile src(sourcesDir()+"/"+id+".cpp");
                    QFile meta(sourcesDir()+"/"+id+".json");
                    if(!src.open(QIODevice::ReadOnly) || !meta.open(QIODevice::ReadOnly)) {
                        result(s,404,false,"Исходник не найден"); return;
                    }
                    const QJsonObject info=QJsonDocument::fromJson(meta.readAll()).object();
                    json(s,200,QJsonObject{{"ok",true},{"code",QString::fromUtf8(src.readAll())},
                                           {"surname",info.value("surname").toString()},
                                           {"title",info.value("title").toString()}, {"id",id}});
                } else result(s,404,false,"Страница не найдена");
                return;
            }
            if(method!="POST" || path!="/api/upload" || !hasLength || !jsonContent) {
                result(s,400,false,"Неверный HTTP-запрос"); return;
            }
            if(buffer->size()-boundary-4<length) return;
            const auto doc=QJsonDocument::fromJson(buffer->mid(boundary+4,length));
            if(!doc.isObject()) { result(s,400,false,"Неверный JSON"); return; }
            disconnect(s,&QTcpSocket::readyRead,s,nullptr);
            upload(s,doc.object());
        });
    }
    static QString findCompiler() {
#ifdef RETROWAVE_GNU_CXX_COMPILER
        const QFileInfo configured(QString::fromUtf8(RETROWAVE_GNU_CXX_COMPILER));
        if (configured.isFile() && configured.isExecutable())
            return configured.absoluteFilePath();
#endif
        return QStandardPaths::findExecutable("g++");
    }
    void upload(QTcpSocket* s, const QJsonObject& obj) {
        if(busy_) { result(s,409,false,"Компиляция уже выполняется"); return; }
        const QString surname=obj.value("surname").toString().trimmed();
        const QString title=obj.value("title").toString().trimmed();
        const QString code=obj.value("code").toString();
        const QString replaceId=obj.value("replaceId").toString();
        if(surname.isEmpty() || surname.size()>60 || title.isEmpty() || title.size()>70 ||
           !QRegularExpression("^[\\p{L}0-9 _.-]+$").match(title).hasMatch() ||
           code.isEmpty() || code.toUtf8().size()>16000 ||
           !QRegularExpression("^[\\p{L} -]+$").match(surname).hasMatch()) {
            result(s,400,false,"Введите фамилию и название функции; исходник не более 16000 байт"); return;
        }
        if(!replaceId.isEmpty()) {
            if(!validUploadId(replaceId)) { result(s,400,false,"Нельзя редактировать системный плагин"); return; }
            bool found=false;
            for(const auto& v:getFunctions_()) {
                const auto o=v.toObject();
                if(o.value("id").toString()==replaceId && o.value("editable").toBool()) found=true;
            }
            if(!found) { result(s,404,false,"Функция для редактирования не найдена"); return; }
        }
        const QString compiler = findCompiler();
        if (compiler.isEmpty()) {
            result(s,500,false,"Компилятор g++ не найден. В Windows соберите сервер с комплектом Desktop Qt 6 MinGW.");
            return;
        }
        const QString base="upload_"+QUuid::createUuid().toString(QUuid::WithoutBraces).replace('-','_');
        QDir().mkpath(sourcesDir());
        QDir().mkpath(outputFolder_);
        const QString sourcePath=sourcesDir()+"/"+base+".cpp";
        const QString metaPath=sourcesDir()+"/"+base+".json";
        const QString outputPath=outputFolder_+"/"+base+pluginSuffix;
        const QString temporary=outputFolder_+"/"+base+".tmp";
        const auto save = [](const QString& path, const QByteArray& bytes) {
            QSaveFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
        };
        const auto metadata=QJsonDocument(QJsonObject{
            {"surname",surname},{"title",title},{"source",base+".cpp"},{"replaces",replaceId}}).toJson();
        if(!save(sourcePath,code.toUtf8()) || !save(metaPath,metadata)) {
            QFile::remove(sourcePath);
            result(s,500,false,"Не удалось сохранить исходник и данные автора"); return;
        }
        const auto discard = [sourcePath,metaPath,temporary] {
            QFile::remove(sourcePath);
            QFile::remove(metaPath);
            QFile::remove(temporary);
        };
        busy_=true;
        QPointer<QTcpSocket> reply(s);
        auto* proc=new QProcess(this);
        proc->setProgram(compiler);
        auto environment = QProcessEnvironment::systemEnvironment();
        const QString compilerDir = QDir::toNativeSeparators(QFileInfo(compiler).absolutePath());
        const QString previousPath = environment.value("PATH");
        environment.insert("PATH", previousPath.isEmpty() ? compilerDir :
                           compilerDir + QDir::listSeparator() + previousPath);
        proc->setProcessEnvironment(environment);
        QStringList arguments{"-std=c++17", "-O2", "-shared", sourcePath, "-o", temporary};
#if defined(Q_OS_MACOS)
        arguments[2] = "-dynamiclib";
#elif !defined(Q_OS_WIN)
        arguments.insert(2, "-fPIC");
#endif
        proc->setArguments(arguments);
        proc->setProcessChannelMode(QProcess::MergedChannels);
        auto* watchdog=new QTimer(proc);
        watchdog->setSingleShot(true);
        connect(watchdog,&QTimer::timeout,proc,[proc] { proc->kill(); });
        connect(proc,&QProcess::finished,this,
            [this,proc,reply,outputPath,temporary,surname,replaceId,base,discard](int code,QProcess::ExitStatus status) {
                busy_=false;
                const QString diagnostics=QString::fromUtf8(proc->readAll()).left(3000);
                proc->deleteLater();
                if(status!=QProcess::NormalExit || code!=0) {
                    discard();
                    result(reply,400,false,"Ошибка компиляции:\n"+diagnostics); return;
                }
                if(!QFile::rename(temporary,outputPath)) {
                    discard();
                    result(reply,500,false,"Не удалось сохранить библиотеку"); return;
                }
                QString error;
                if(!onCompiled_(outputPath,replaceId,error)) {
                    QFile::remove(outputPath);
                    discard();
                    result(reply,400,false,"Проверка плагина: "+error); return;
                }
                json(reply,200,QJsonObject{{"ok",true},{"id",base},
                    {"message",QString(replaceId.isEmpty()?"Создана":"Изменена")+
                               " библиотека автора "+surname+". Клиент получил новый список."}});
            });
        connect(proc,&QProcess::errorOccurred,this,[this,proc,reply,discard](QProcess::ProcessError error) {
            if(error==QProcess::FailedToStart) {
                busy_=false;
                discard();
                result(reply,500,false,"Не удалось запустить компилятор:\n" +
                       proc->program() + "\n" + proc->errorString());
                proc->deleteLater();
            }
        });
        proc->start();
        watchdog->start(15000);
    }
};
