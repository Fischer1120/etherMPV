#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariant>

class RenderProfiles final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList profileNames READ profileNames NOTIFY stateChanged)
    Q_PROPERTY(int selectedIndex READ selectedIndex NOTIFY stateChanged)
    Q_PROPERTY(bool canDelete READ canDelete NOTIFY stateChanged)
    Q_PROPERTY(int changeCount READ changeCount NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap options READ options NOTIFY stateChanged)
    Q_PROPERTY(QVariantList shaders READ shaders NOTIFY stateChanged)
    Q_PROPERTY(bool comparing READ comparing WRITE setComparing NOTIFY comparingChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY noticeChanged)
    Q_PROPERTY(QString configPath READ configPath CONSTANT)

public:
    explicit RenderProfiles(QObject *parent = nullptr);

    QStringList profileNames() const;
    int selectedIndex() const;
    bool canDelete() const;
    int changeCount() const;
    QVariantMap options() const;
    QVariantList shaders() const;
    bool comparing() const;
    void setComparing(bool comparing);
    QString notice() const;
    bool failed() const;
    QString configPath() const;

    Q_INVOKABLE void apply();
    Q_INVOKABLE void select(int index);
    Q_INVOKABLE void setOption(const QString &key, const QVariant &value);
    Q_INVOKABLE void resetOption(const QString &key);
    Q_INVOKABLE void resetDefaults();
    Q_INVOKABLE void revert();
    Q_INVOKABLE void save();
    Q_INVOKABLE bool saveAs(const QString &name);
    Q_INVOKABLE void removeSelected();
    Q_INVOKABLE void addShader(const QUrl &file);
    Q_INVOKABLE void addBundledShader(const QString &id);
    Q_INVOKABLE void enableShader(int index, bool enabled);
    Q_INVOKABLE void moveShader(int index, int direction);
    Q_INVOKABLE void removeShader(int index);
    Q_INVOKABLE void setIccProfile(const QUrl &file);
    Q_INVOKABLE void importProfile(const QUrl &file);
    Q_INVOKABLE void exportProfile(const QUrl &file);
    Q_INVOKABLE QString readConfig();
    Q_INVOKABLE bool writeConfig(const QString &contents);

signals:
    void stateChanged();
    void comparingChanged();
    void noticeChanged();
    void applyRequested(QVariantMap options, bool adaptive);

private:
    struct Shader {
        QString source;
        bool enabled = true;
        bool operator==(const Shader &) const = default;
    };
    struct Settings {
        QVariantMap options;
        QList<Shader> shaders;
    };
    struct Profile {
        QString id;
        QString name;
        Settings saved;
        Settings defaults;
        bool builtIn = false;
    };

    static QList<Profile> builtIns();
    static QVariant normalize(const QString &key, const QVariant &value);
    static QString shaderPath(const QString &source);
    static QJsonObject encode(const Profile &profile);
    static bool decode(const QJsonObject &object, Profile &profile);
    bool persist(const QList<Profile> &entries, int index);
    void load();
    void activate(int index);
    void changed();
    void report(const QString &message, bool error = false);
    QString uniqueName(const QString &requested) const;
    bool addProfile(Profile profile);
    void appendShader(const QString &source);

    QList<Profile> entries_;
    int selected_ = 0;
    Settings draft_;
    bool comparing_ = false;
    bool failed_ = false;
    QString notice_;
    QString directory_;
};
