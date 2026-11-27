#include "wpd.h"

#include <windows.h>
#include <oleauto.h>
#include <PortableDevice.h>
#include <PortableDeviceApi.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QRegularExpression>

#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace
{
    QString hrText(HRESULT hr)
    {
        return QStringLiteral("HRESULT 0x%1").arg(quint32(hr), 8, 16, QLatin1Char('0'));
    }

    struct ObjInfo
    {
        QString id;
        QString name;
        bool folder = false;
        quint64 size = 0;
        QDateTime modified;
    };

    QString takeString(IPortableDeviceValues* values, REFPROPERTYKEY key)
    {
        PWSTR raw = nullptr;
        QString result;
        if (SUCCEEDED(values->GetStringValue(key, &raw)) && raw)
            result = QString::fromWCharArray(raw);
        CoTaskMemFree(raw);
        return result;
    }

    ObjInfo parseValues(IPortableDeviceValues* values)
    {
        ObjInfo info;
        info.id = takeString(values, WPD_OBJECT_ID);
        info.name = takeString(values, WPD_OBJECT_ORIGINAL_FILE_NAME);
        if (info.name.isEmpty())
            info.name = takeString(values, WPD_OBJECT_NAME);

        GUID type = GUID_NULL;
        if (SUCCEEDED(values->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &type)))
            info.folder = IsEqualGUID(type, WPD_CONTENT_TYPE_FOLDER) || IsEqualGUID(type, WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT);

        ULONGLONG size = 0;
        if (SUCCEEDED(values->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &size)))
            info.size = size;

        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(values->GetValue(WPD_OBJECT_DATE_MODIFIED, &pv)) && pv.vt == VT_DATE)
        {
            // MTP reports wall-clock time of the phone, so treat it as local time.
            SYSTEMTIME st{};
            if (VariantTimeToSystemTime(pv.date, &st))
                info.modified = QDateTime(QDate(st.wYear, st.wMonth, st.wDay), QTime(st.wHour, st.wMinute, st.wSecond));
        }
        PropVariantClear(&pv);
        return info;
    }

    class BulkCallback final : public IPortableDevicePropertiesBulkCallback
    {
    public:
        explicit BulkCallback(QHash<QString, ObjInfo>* out) : m_out(out)
        {
            m_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        }

        STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
        {
            if (!ppv)
                return E_POINTER;
            if (riid == IID_IUnknown || riid == IID_IPortableDevicePropertiesBulkCallback)
            {
                *ppv = static_cast<IPortableDevicePropertiesBulkCallback*>(this);
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_ref); }
        STDMETHODIMP_(ULONG) Release() override
        {
            const ULONG ref = InterlockedDecrement(&m_ref);
            if (ref == 0)
                delete this;
            return ref;
        }

        STDMETHODIMP OnStart(REFGUID) override { return S_OK; }
        STDMETHODIMP OnProgress(REFGUID, IPortableDeviceValuesCollection* results) override
        {
            DWORD count = 0;
            if (results && SUCCEEDED(results->GetCount(&count)))
            {
                for (DWORD i = 0; i < count; ++i)
                {
                    ComPtr<IPortableDeviceValues> values;
                    if (SUCCEEDED(results->GetAt(i, &values)))
                    {
                        ObjInfo info = parseValues(values.Get());
                        if (!info.id.isEmpty())
                            m_out->insert(info.id, info);
                    }
                }
            }
            return S_OK;
        }
        STDMETHODIMP OnEnd(REFGUID, HRESULT hr) override
        {
            m_result = hr;
            SetEvent(m_done);
            return S_OK;
        }

        bool wait(DWORD ms) const { return WaitForSingleObject(m_done, ms) == WAIT_OBJECT_0; }
        HRESULT result() const { return m_result; }

    private:
        ~BulkCallback() { CloseHandle(m_done); }

        LONG m_ref = 1;
        HANDLE m_done = nullptr;
        HRESULT m_result = S_OK;
        QHash<QString, ObjInfo>* m_out;
    };
}

ComScope::ComScope(bool apartmentThreaded)
{
    // RPC_E_CHANGED_MODE means the thread already runs an STA (Qt GUI thread), which is fine for WPD.
    m_owns = SUCCEEDED(CoInitializeEx(nullptr, apartmentThreaded ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED));
}

ComScope::~ComScope()
{
    if (m_owns)
        CoUninitialize();
}

QVector<DeviceInfo> wpd::listDevices()
{
    QVector<DeviceInfo> out;
    ComPtr<IPortableDeviceManager> manager;
    if (FAILED(CoCreateInstance(CLSID_PortableDeviceManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager))))
        return out;

    manager->RefreshDeviceList();
    DWORD count = 0;
    if (FAILED(manager->GetDevices(nullptr, &count)) || count == 0)
        return out;

    std::vector<PWSTR> ids(count, nullptr);
    if (SUCCEEDED(manager->GetDevices(ids.data(), &count)))
    {
        for (DWORD i = 0; i < count; ++i)
        {
            DeviceInfo info;
            info.id = QString::fromWCharArray(ids[i]);
            DWORD len = 0;
            if (SUCCEEDED(manager->GetDeviceFriendlyName(ids[i], nullptr, &len)) && len > 0)
            {
                std::wstring name(len, L'\0');
                if (SUCCEEDED(manager->GetDeviceFriendlyName(ids[i], name.data(), &len)))
                    info.name = QString::fromWCharArray(name.c_str());
            }
            if (info.name.isEmpty())
                info.name = info.id;
            out.push_back(info);
        }
    }
    for (PWSTR id : ids)
        CoTaskMemFree(id);
    return out;
}

struct MtpDevice::Impl
{
    ComPtr<IPortableDevice> device;
    ComPtr<IPortableDeviceContent> content;
    ComPtr<IPortableDeviceProperties> props;
    ComPtr<IPortableDevicePropertiesBulk> bulk;
    ComPtr<IPortableDeviceKeyCollection> keys;

    QVector<QString> children(const QString& parent)
    {
        QVector<QString> out;
        ComPtr<IEnumPortableDeviceObjectIDs> objects;
        if (FAILED(content->EnumObjects(0, parent.toStdWString().c_str(), nullptr, &objects)))
            return out;
        for (;;)
        {
            PWSTR batch[128] = {};
            ULONG fetched = 0;
            const HRESULT hr = objects->Next(128, batch, &fetched);
            for (ULONG i = 0; i < fetched; ++i)
            {
                out.push_back(QString::fromWCharArray(batch[i]));
                CoTaskMemFree(batch[i]);
            }
            if (hr != S_OK || fetched == 0)
                break;
        }
        return out;
    }

    ObjInfo info(const QString& id)
    {
        ComPtr<IPortableDeviceValues> values;
        if (FAILED(props->GetValues(id.toStdWString().c_str(), keys.Get(), &values)))
            return {};
        ObjInfo result = parseValues(values.Get());
        result.id = id;
        return result;
    }

    // One round trip per object is painfully slow over USB for a camera roll of thousands
    // of files, so ask the driver for all properties in one bulk request when it supports it.
    QVector<ObjInfo> infos(const QVector<QString>& ids, const std::function<bool()>& cancelled)
    {
        QVector<ObjInfo> out;
        out.reserve(ids.size());
        constexpr int kChunk = 500;
        for (int start = 0; start < ids.size(); start += kChunk)
        {
            if (cancelled && cancelled())
                break;
            const QVector<QString> chunk = ids.mid(start, kChunk);
            QHash<QString, ObjInfo> found;
            if (bulk)
                bulkInfos(chunk, found);
            for (const QString& id : chunk)
            {
                auto it = found.constFind(id);
                out.push_back(it != found.constEnd() ? *it : info(id));
            }
        }
        return out;
    }

    void bulkInfos(const QVector<QString>& ids, QHash<QString, ObjInfo>& found)
    {
        ComPtr<IPortableDevicePropVariantCollection> objectIds;
        if (FAILED(CoCreateInstance(CLSID_PortableDevicePropVariantCollection, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&objectIds))))
            return;
        std::vector<std::wstring> storage;
        storage.reserve(ids.size());
        for (const QString& id : ids)
        {
            storage.push_back(id.toStdWString());
            PROPVARIANT pv;
            PropVariantInit(&pv);
            pv.vt = VT_LPWSTR;
            pv.pwszVal = storage.back().data();
            objectIds->Add(&pv); // Add copies the value, so no PropVariantClear on our buffer.
        }

        auto* callback = new BulkCallback(&found);
        GUID context = GUID_NULL;
        if (SUCCEEDED(bulk->QueueGetValuesByObjectList(objectIds.Get(), keys.Get(), callback, &context))
            && SUCCEEDED(bulk->Start(context)))
        {
            if (!callback->wait(120000))
                bulk->Cancel(context);
        }
        callback->Release();
    }
};

MtpDevice::MtpDevice() : d(std::make_unique<Impl>()) {}
MtpDevice::~MtpDevice()
{
    if (d->device)
        d->device->Close();
}

bool MtpDevice::open(const QString& deviceId, QString* error)
{
    ComPtr<IPortableDeviceValues> client;
    HRESULT hr = CoCreateInstance(CLSID_PortableDeviceValues, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&client));
    if (FAILED(hr))
    {
        if (error)
            *error = QStringLiteral("Cannot create WPD client info (%1)").arg(hrText(hr));
        return false;
    }
    client->SetStringValue(WPD_CLIENT_NAME, L"PhoneSync");
    client->SetUnsignedIntegerValue(WPD_CLIENT_MAJOR_VERSION, 1);
    client->SetUnsignedIntegerValue(WPD_CLIENT_MINOR_VERSION, 0);
    client->SetUnsignedIntegerValue(WPD_CLIENT_REVISION, 0);
    client->SetUnsignedIntegerValue(WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE, SECURITY_IMPERSONATION);
    client->SetUnsignedIntegerValue(WPD_CLIENT_DESIRED_ACCESS, GENERIC_READ);

    hr = CoCreateInstance(CLSID_PortableDeviceFTM, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d->device));
    if (SUCCEEDED(hr))
        hr = d->device->Open(deviceId.toStdWString().c_str(), client.Get());
    if (SUCCEEDED(hr))
        hr = d->device->Content(&d->content);
    if (SUCCEEDED(hr))
        hr = d->content->Properties(&d->props);
    if (SUCCEEDED(hr))
        hr = CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d->keys));
    if (FAILED(hr))
    {
        if (error)
        {
            *error = hr == E_ACCESSDENIED
                ? QCoreApplication::translate("MtpDevice", "Access denied. Unlock the phone and allow file transfer (MTP).")
                : QCoreApplication::translate("MtpDevice", "Cannot open device (%1)").arg(hrText(hr));
        }
        d->device.Reset();
        return false;
    }

    for (const PROPERTYKEY& key : { WPD_OBJECT_ID, WPD_OBJECT_NAME, WPD_OBJECT_ORIGINAL_FILE_NAME,
                                    WPD_OBJECT_CONTENT_TYPE, WPD_OBJECT_SIZE, WPD_OBJECT_DATE_MODIFIED })
        d->keys->Add(key);

    d->props.As(&d->bulk);
    return true;
}

QString MtpDevice::serialNumber()
{
    if (!d->props)
        return {};
    ComPtr<IPortableDeviceKeyCollection> keys;
    if (FAILED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&keys))))
        return {};
    keys->Add(WPD_DEVICE_SERIAL_NUMBER);
    ComPtr<IPortableDeviceValues> values;
    if (FAILED(d->props->GetValues(WPD_DEVICE_OBJECT_ID, keys.Get(), &values)))
        return {};
    return takeString(values.Get(), WPD_DEVICE_SERIAL_NUMBER).trimmed();
}

QString wpd::readSerial(const QString& deviceId)
{
    MtpDevice device;
    return device.open(deviceId, nullptr) ? device.serialNumber() : QString();
}

QVector<QString> MtpDevice::findFolders(const QString& path)
{
    static const QRegularExpression separators(QStringLiteral("[/\\\\]"));
    const QStringList parts = path.split(separators, Qt::SkipEmptyParts);
    QVector<QString> result;
    if (!d->content)
        return result;

    for (const QString& storage : d->children(QString::fromWCharArray(WPD_DEVICE_OBJECT_ID)))
    {
        QString current = storage;
        for (const QString& part : parts)
        {
            QString next;
            for (const ObjInfo& child : d->infos(d->children(current), {}))
            {
                if (child.folder && child.name.compare(part, Qt::CaseInsensitive) == 0)
                {
                    next = child.id;
                    break;
                }
            }
            current = next;
            if (current.isEmpty())
                break;
        }
        if (!current.isEmpty())
            result.push_back(current);
    }
    return result;
}

QVector<RemoteFile> MtpDevice::listFilesRecursive(const QString& folderId, const std::function<bool()>& cancelled)
{
    QVector<RemoteFile> out;
    QVector<QString> pending{ folderId };
    while (!pending.isEmpty())
    {
        if (cancelled && cancelled())
            break;
        const QString folder = pending.takeLast();
        for (const ObjInfo& child : d->infos(d->children(folder), cancelled))
        {
            if (child.folder)
            {
                pending.push_back(child.id);
                continue;
            }
            if (child.name.isEmpty())
                continue;
            out.push_back({ child.id, child.name, child.size, child.modified });
        }
    }
    return out;
}

bool MtpDevice::download(const RemoteFile& file, const QString& destPath,
                         const std::function<bool(quint64)>& onChunk, QString* error)
{
    auto fail = [error](const QString& message) {
        if (error)
            *error = message;
        return false;
    };

    ComPtr<IPortableDeviceResources> resources;
    HRESULT hr = d->content->Transfer(&resources);
    if (FAILED(hr))
        return fail(QStringLiteral("Transfer interface unavailable (%1)").arg(hrText(hr)));

    DWORD optimal = 0;
    ComPtr<IStream> stream;
    hr = resources->GetStream(file.objectId.toStdWString().c_str(), WPD_RESOURCE_DEFAULT, STGM_READ, &optimal, &stream);
    if (FAILED(hr))
        return fail(QStringLiteral("Cannot read from phone (%1)").arg(hrText(hr)));
    if (optimal == 0 || optimal > 8u * 1024 * 1024)
        optimal = 1024 * 1024;

    const QString partPath = destPath + QStringLiteral(".part");
    QFile out(partPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return fail(QStringLiteral("Cannot create %1: %2").arg(partPath, out.errorString()));

    std::vector<char> buffer(optimal);
    quint64 total = 0;
    for (;;)
    {
        ULONG read = 0;
        hr = stream->Read(buffer.data(), optimal, &read);
        if (read > 0)
        {
            if (out.write(buffer.data(), read) != qint64(read))
            {
                out.remove();
                return fail(QStringLiteral("Write failed: %1").arg(out.errorString()));
            }
            total += read;
            if (onChunk && !onChunk(read))
            {
                out.remove();
                return fail(QStringLiteral("Cancelled"));
            }
        }
        if (FAILED(hr))
        {
            out.remove();
            return fail(QStringLiteral("Read failed (%1)").arg(hrText(hr)));
        }
        if (read == 0 || hr == S_FALSE)
            break;
    }

    if (file.size > 0 && total != file.size)
    {
        out.remove();
        return fail(QStringLiteral("Size mismatch: got %1 of %2 bytes").arg(total).arg(file.size));
    }

    out.flush();
    if (file.modified.isValid())
        out.setFileTime(file.modified, QFileDevice::FileModificationTime);
    out.close();

    QFile::remove(destPath);
    if (!QFile::rename(partPath, destPath))
    {
        QFile::remove(partPath);
        return fail(QStringLiteral("Cannot rename %1").arg(partPath));
    }
    return true;
}
