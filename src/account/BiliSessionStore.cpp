#ifdef HAVE_LIBSECRET
#include <libsecret/secret.h>
#include <thread>
#include <QSemaphore>
#endif

#include "BiliSessionStore.h"

#include <QCoreApplication>
#include <QSettings>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dpapi.h>
#elif defined(Q_OS_MACOS)
#include <Security/Security.h>
#endif

using namespace Qt::StringLiterals;

namespace {
constexpr int maxRecordBytes = 2048;
constexpr auto disabled = "bilibili/session-storage-disabled";

#ifdef Q_OS_WIN
constexpr auto protectedSession = "bilibili/protected-session";

QByteArray protect(const QByteArray &input, bool encrypt)
{
    if (input.isEmpty() || input.size() > 8192)
        return {};
    DATA_BLOB in{DWORD(input.size()), reinterpret_cast<BYTE *>(const_cast<char *>(input.constData()))};
    DATA_BLOB out{};
    // Current user only. Do not use CRYPTPROTECT_LOCAL_MACHINE or show system dialogs.
    const auto ok = encrypt
        ? CryptProtectData(&in, L"etherMPV Bilibili", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
        : CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    if (!ok)
        return {};
    QByteArray result(reinterpret_cast<const char *>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}

QByteArray readRecord(QSettings &settings)
{
    return protect(settings.value(QLatin1StringView(protectedSession)).toByteArray(), false);
}

bool writeRecord(QSettings &settings, const QByteArray &record)
{
    const auto bytes = protect(record, true);
    if (bytes.isEmpty())
        return false;
    settings.setValue(QLatin1StringView(protectedSession), bytes);
    return true;
}

bool deleteRecord(QSettings &settings)
{
    settings.remove(QLatin1StringView(protectedSession));
    return true;
}

#elif defined(Q_OS_MACOS)
CFMutableDictionaryRef keychainQuery()
{
    const auto query = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                 &kCFTypeDictionaryValueCallBacks);
    // Keep the original MpvDesktop.Bilibili service for existing users.
    const auto service = (QCoreApplication::applicationName() + u".Bilibili"_s).toCFString();
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, service);
    CFDictionarySetValue(query, kSecAttrAccount, CFSTR("WebSession"));
    CFRelease(service);
    return query;
}

QByteArray readRecord(QSettings &)
{
    const auto query = keychainQuery();
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
    CFDictionarySetValue(query, kSecUseAuthenticationUI, kSecUseAuthenticationUIFail);
    CFTypeRef result = nullptr;
    const auto status = SecItemCopyMatching(query, &result);
    CFRelease(query);
    if (status != errSecSuccess || !result)
        return {};
    QByteArray bytes;
    if (CFGetTypeID(result) == CFDataGetTypeID()) {
        const auto data = static_cast<CFDataRef>(result);
        const auto length = CFDataGetLength(data);
        if (length <= maxRecordBytes)
            bytes = QByteArray(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), length);
    }
    CFRelease(result);
    return bytes;
}

bool writeRecord(QSettings &, const QByteArray &record)
{
    const auto data = CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(record.constData()), record.size());
    if (!data)
        return false;
    const auto query = keychainQuery();
    const auto values = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(values, kSecValueData, data);
    auto status = SecItemUpdate(query, values);
    if (status == errSecItemNotFound) {
        CFDictionarySetValue(query, kSecValueData, data);
        status = SecItemAdd(query, nullptr);
    }
    CFRelease(values);
    CFRelease(query);
    CFRelease(data);
    return status == errSecSuccess;
}

bool deleteRecord(QSettings &)
{
    const auto query = keychainQuery();
    const auto status = SecItemDelete(query);
    CFRelease(query);
    return status == errSecSuccess || status == errSecItemNotFound;
}

#elif defined(HAVE_LIBSECRET)
const SecretSchema schema = {
    "org.mpvdesktop.player.Bilibili", SECRET_SCHEMA_NONE,
    {{"application", SECRET_SCHEMA_ATTRIBUTE_STRING}, {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING}}
};
constexpr auto hasSecret = "bilibili/has-secret";

// A locked or unavailable desktop wallet must not block startup indefinitely.
template<typename Operation>
auto withWallet(Operation operation)
{
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    QSemaphore finished;
    std::jthread timeout([&] {
        if (!finished.tryAcquire(1, 2000))
            g_cancellable_cancel(cancel);
    });
    const auto app = QCoreApplication::applicationName().toUtf8();
    auto result = operation(app.constData(), cancel);
    finished.release();
    return result;
}

QByteArray readRecord(QSettings &settings)
{
    if (!settings.value(QLatin1StringView(hasSecret)).toBool())
        return {};
    return withWallet([](const char *app, GCancellable *cancel) {
        char *password = secret_password_lookup_sync(&schema, cancel, nullptr, "application", app, nullptr);
        if (!password)
            return QByteArray();
        QByteArray bytes(password);
        secret_password_free(password);
        return bytes;
    });
}

bool writeRecord(QSettings &settings, const QByteArray &record)
{
    const bool saved = withWallet([&](const char *app, GCancellable *cancel) {
        return secret_password_store_sync(&schema, SECRET_COLLECTION_DEFAULT, "etherMPV Bilibili",
                                          record.constData(), cancel, nullptr, "application", app, nullptr);
    });
    if (saved)
        settings.setValue(QLatin1StringView(hasSecret), true);
    return saved;
}

bool deleteRecord(QSettings &settings)
{
    if (!settings.value(QLatin1StringView(hasSecret)).toBool())
        return true;
    const bool removed = withWallet([](const char *app, GCancellable *cancel) {
        return secret_password_clear_sync(&schema, cancel, nullptr, "application", app, nullptr);
    });
    if (removed)
        settings.remove(QLatin1StringView(hasSecret));
    return removed;
}
#else
QByteArray readRecord(QSettings &) { return {}; }
bool writeRecord(QSettings &, const QByteArray &) { return false; }
bool deleteRecord(QSettings &) { return true; }
#endif
}

QByteArray BiliSessionStore::load()
{
    QSettings settings;
    settings.setFallbacksEnabled(false);
    if (settings.value(QLatin1StringView(disabled)).toBool())
        return {};
    const auto record = readRecord(settings);
    return record.size() <= maxRecordBytes ? record : QByteArray();
}

bool BiliSessionStore::save(const QByteArray &record)
{
    QSettings settings;
    settings.setFallbacksEnabled(false);
    if (record.isEmpty() || record.size() > maxRecordBytes || !writeRecord(settings, record))
        return false;
    settings.remove(QLatin1StringView(disabled));
    settings.sync();
    return settings.status() == QSettings::NoError;
}

bool BiliSessionStore::clear()
{
    QSettings settings;
    settings.setFallbacksEnabled(false);
    // Suppress stale credentials across restarts even when the wallet is locked.
    settings.setValue(QLatin1StringView(disabled), true);
    settings.sync();
    if (!deleteRecord(settings))
        return false;
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return false;
    settings.remove(QLatin1StringView(disabled));
    settings.sync();
    return settings.status() == QSettings::NoError;
}
