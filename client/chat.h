#pragma once

#include <QColor>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QTextDocument>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QVBoxLayout>
#include <functional>
#include <utility>

class Chat : public QWidget {
public:
    using Send = std::function<void(const QJsonObject&)>;

    explicit Chat(Send send, QWidget* parent = nullptr)
        : QWidget(parent), send_(std::move(send)) {
        auto* layout = new QHBoxLayout(this);
        auto* members = new QGroupBox("Участники");
        auto* membersLayout = new QVBoxLayout(members);
        users_ = new QListWidget;
        users_->setContextMenuPolicy(Qt::CustomContextMenu);
        membersLayout->addWidget(users_, 1);
        rename_ = new QPushButton("ПЕРЕИМЕНОВАТЬ СЕБЯ");
        rename_->setObjectName("secondary");
        membersLayout->addWidget(rename_);
        layout->addWidget(members);

        auto* panel = new QGroupBox("Чат");
        auto* chatLayout = new QVBoxLayout(panel);
        history_ = new QTextEdit;
        history_->setReadOnly(true);
        history_->document()->setMaximumBlockCount(1000);
        chatLayout->addWidget(history_, 1);
        auto* input = new QHBoxLayout;
        message_ = new QLineEdit;
        message_->setMaxLength(2000);
        message_->setPlaceholderText("Сообщение в общий чат");
        sendButton_ = new QPushButton("ОТПРАВИТЬ");
        sendButton_->setObjectName("primary");
        input->addWidget(message_, 1);
        input->addWidget(sendButton_);
        chatLayout->addLayout(input);
        auto* statPanel = new QGroupBox("Статистика чата");
        auto* statLayout = new QVBoxLayout(statPanel);
        stats_ = new QLabel;
        stats_->setWordWrap(true);
        statLayout->addWidget(stats_);
        chatLayout->addWidget(statPanel);
        layout->addWidget(panel, 1);

        connect(rename_, &QPushButton::clicked, this, [this] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, "Переименовать себя",
                "Новое имя (до 24 символов)", QLineEdit::Normal, name_, &ok).trimmed();
            if (ok && !id_.isEmpty()) send_({{"type", "chat_rename"}, {"name", name}});
        });
        connect(users_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            const auto* item = users_->itemAt(pos);
            if (!item) return;
            const QString recipient = item->data(Qt::UserRole).toString();
            const QString name = item->data(Qt::UserRole + 1).toString();
            if (recipient == id_) return;
            QMenu menu(this);
            auto* action = menu.addAction("Отправить личное сообщение");
            if (menu.exec(users_->viewport()->mapToGlobal(pos)) != action) return;
            bool ok = false;
            const QString message = QInputDialog::getText(this, "Личное сообщение",
                "Получатель — " + name, QLineEdit::Normal, {}, &ok).trimmed();
            if (ok && !id_.isEmpty() && !message.isEmpty())
                send_({{"type", "chat_private"}, {"to", name}, {"toId", recipient}, {"text", message.left(2000)}});
        });
        const auto post = [this] {
            const QString message = message_->text().trimmed();
            if (id_.isEmpty() || message.isEmpty()) return;
            send_({{"type", "chat_public"}, {"text", message}});
            message_->clear();
            message_->setFocus();
        };
        connect(sendButton_, &QPushButton::clicked, this, post);
        connect(message_, &QLineEdit::returnPressed, this, post);
        updateControls();
    }

    void reset() {
        id_.clear();
        name_.clear();
        users_->clear();
        history_->clear();
        message_->clear();
        colors_.clear();
        publicCount_ = privateCount_ = 0;
        updateControls();
    }

    void process(const QJsonObject& packet) {
        const QString type = packet.value("type").toString();
        if (type == "chat_joined") {
            const bool firstJoin = id_.isEmpty();
            id_ = packet.value("id").toString();
            name_ = packet.value("name").toString();
            if (firstJoin)
                for (const auto& entry : packet.value("history").toArray()) appendMessage(entry.toObject());
        } else if (type == "chat_users") {
            users_->clear();
            const auto users = packet.value("users").toArray();
            for (const auto& entry : users) {
                const auto user = entry.toObject();
                const QString id = user.value("id").toString();
                const QString name = user.value("name").toString();
                const bool self = id == id_;
                auto* item = new QListWidgetItem(self ? name + " (вы)" : name);
                item->setData(Qt::UserRole, id);
                item->setData(Qt::UserRole + 1, name);
                item->setForeground(color(id));
                if (self) users_->insertItem(0, item); else users_->addItem(item);
            }
        } else if (type == "chat_public_message" || type == "chat_private_message") {
            appendMessage(packet);
        } else if (type == "chat_notice") {
            appendLine({}, packet.value("text").toString(), QColor("#91aac3"), QColor("#91aac3"));
        } else if (type == "chat_error") {
            appendLine({}, packet.value("message").toString(), QColor("#f7a6a6"), QColor("#f7a6a6"));
        }
        updateControls();
    }

private:
    Send send_;
    QListWidget* users_ = nullptr;
    QTextEdit* history_ = nullptr;
    QLineEdit* message_ = nullptr;
    QPushButton *rename_ = nullptr, *sendButton_ = nullptr;
    QLabel* stats_ = nullptr;
    QString id_, name_;
    QHash<QString, QColor> colors_;
    int publicCount_ = 0, privateCount_ = 0;

    QColor color(const QString& id) {
        const auto it = colors_.constFind(id);
        if (it != colors_.cend()) return it.value();
        const int index = static_cast<int>(colors_.size());
        const QColor value = QColor::fromHsl(index * 137 % 360, 175, 170 + index % 3 * 12);
        colors_.insert(id, value);
        return value;
    }

    void appendLine(const QString& prefix, const QString& text, const QColor& author, const QColor& body) {
        const bool follow = history_->verticalScrollBar()->value() == history_->verticalScrollBar()->maximum();
        QTextCursor cursor(history_->document());
        cursor.movePosition(QTextCursor::End);
        if (!history_->document()->isEmpty()) cursor.insertBlock();
        QTextCharFormat format;
        format.setForeground(author);
        cursor.insertText(prefix, format);
        format.setForeground(body);
        cursor.insertText(text, format);
        if (follow) history_->verticalScrollBar()->setValue(history_->verticalScrollBar()->maximum());
    }

    void appendMessage(const QJsonObject& packet) {
        const bool personal = packet.value("type").toString() == "chat_private_message";
        const QColor author = color(packet.value("fromId").toString());
        const QString from = packet.value("from").toString();
        QString prefix = "[" + packet.value("time").toString() + "] " + from;
        if (personal) {
            prefix += " → " + packet.value("to").toString() + " (личное)";
            ++privateCount_;
        } else {
            ++publicCount_;
        }
        appendLine(prefix + ": ", packet.value("text").toString(), author,
                   personal ? author : QColor("#d7eaff"));
    }

    void updateControls() {
        const bool joined = !id_.isEmpty();
        rename_->setEnabled(joined);
        message_->setEnabled(joined);
        sendButton_->setEnabled(joined);
        stats_->setText(joined ? QString("В сети: %1   •   Общих сообщений получено: %2   •   Личных: %3")
            .arg(users_->count()).arg(publicCount_).arg(privateCount_)
            : QString("Подключитесь к серверу для входа в чат"));
    }
};
