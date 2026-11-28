// vcam_decls.h - declarations absentes des en-tetes MinGW (ou de certaines versions du SDK), recopiees depuis
// le SDK Windows (mfvirtualcamera.h et mfidl.h, depot microsoft/win32metadata). Copie de essai/src/vcam_decls.h :
// gardes ajoutees pour le SDK de MSVC, CLSID du produit, dossier de donnees dans donnees.h.
#pragma once
#include <windows.h>
#include <mfobjects.h>
#include <mfidl.h>
#include <devpropdef.h>

// MinGW associe l'IID a la classe par __CRT_UUID_DECL ; MSVC le fait par MIDL_INTERFACE.
#ifdef __CRT_UUID_DECL
#define VCAM_UUID_DECL(...) __CRT_UUID_DECL(__VA_ARGS__)
#else
#define VCAM_UUID_DECL(...)
#endif

// --- mfidl.h ---------------------------------------------------------------
#ifndef __IMFMediaStream2_INTERFACE_DEFINED__
#define __IMFMediaStream2_INTERFACE_DEFINED__
MIDL_INTERFACE("C5BC37D6-75C7-46A1-A132-81B5F723C20F")
IMFMediaStream2 : public IMFMediaStream {
public:
    virtual HRESULT STDMETHODCALLTYPE SetStreamState(MF_STREAM_STATE value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStreamState(MF_STREAM_STATE* value) = 0;
};
VCAM_UUID_DECL(IMFMediaStream2, 0xC5BC37D6, 0x75C7, 0x46A1, 0xA1, 0x32, 0x81, 0xB5, 0xF7, 0x23, 0xC2, 0x0F)
#endif

// Le SDK declare l'enumeration et l'interface dans le meme bloc (NTDDI_WIN10_VB) : une seule garde.
#ifndef __IMFSampleAllocatorControl_INTERFACE_DEFINED__
#define __IMFSampleAllocatorControl_INTERFACE_DEFINED__
typedef enum MFSampleAllocatorUsage {
    MFSampleAllocatorUsage_UsesProvidedAllocator = 0,
    MFSampleAllocatorUsage_UsesCustomAllocator = 1,
    MFSampleAllocatorUsage_DoesNotAllocate = 2
} MFSampleAllocatorUsage;

MIDL_INTERFACE("DA62B958-3A38-4A97-BD27-149C640C0771")
IMFSampleAllocatorControl : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE SetDefaultAllocator(DWORD dwOutputStreamID, IUnknown* pAllocator) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAllocatorUsage(DWORD dwOutputStreamID, DWORD* pdwInputStreamID,
                                                        MFSampleAllocatorUsage* peUsage) = 0;
};
VCAM_UUID_DECL(IMFSampleAllocatorControl, 0xDA62B958, 0x3A38, 0x4A97, 0xBD, 0x27, 0x14, 0x9C, 0x64, 0x0C, 0x07, 0x71)
#endif

// --- ks.h (IKsControl n'est declare par MinGW que sous certaines conditions ; MSVC : ksproxy.h) --
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201 4214)   // en-tetes du SDK : struct ou union anonymes, champs de bits
#include <ks.h>
#include <ksproxy.h>
#pragma warning(pop)
#else
#include <ks.h>
#endif
#ifndef _IKsControl_
#define _IKsControl_
struct IKsControl : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE KsProperty(PKSPROPERTY Property, ULONG PropertyLength, LPVOID PropertyData,
                                                 ULONG DataLength, ULONG* BytesReturned) = 0;
    virtual HRESULT STDMETHODCALLTYPE KsMethod(PKSMETHOD Method, ULONG MethodLength, LPVOID MethodData,
                                               ULONG DataLength, ULONG* BytesReturned) = 0;
    virtual HRESULT STDMETHODCALLTYPE KsEvent(PKSEVENT Event, ULONG EventLength, LPVOID EventData,
                                              ULONG DataLength, ULONG* BytesReturned) = 0;
};
#endif

// --- mfvirtualcamera.h -----------------------------------------------------
#ifndef __mfvirtualcamera_h__
typedef enum { MFVirtualCameraType_SoftwareCameraSource = 0 } MFVirtualCameraType;
typedef enum { MFVirtualCameraLifetime_Session = 0, MFVirtualCameraLifetime_System = 1 } MFVirtualCameraLifetime;
typedef enum { MFVirtualCameraAccess_CurrentUser = 0, MFVirtualCameraAccess_AllUsers = 1 } MFVirtualCameraAccess;

MIDL_INTERFACE("6338B23A-3042-49D2-A3EA-EC0FED815407")
IMFCameraSyncObject : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE WaitOnSignal(DWORD timeOutInMs) = 0;
    virtual void STDMETHODCALLTYPE Shutdown(void) = 0;
};

MIDL_INTERFACE("1C08A864-EF6C-4C75-AF59-5F2D68DA9563")
IMFVirtualCamera : public IMFAttributes {
public:
    virtual HRESULT STDMETHODCALLTYPE AddDeviceSourceInfo(LPCWSTR DeviceSourceInfo) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProperty(const DEVPROPKEY* pKey, DEVPROPTYPE Type, const BYTE* pbData, ULONG cbData) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddRegistryEntry(LPCWSTR EntryName, LPCWSTR SubkeyPath, DWORD dwRegType,
                                                       const BYTE* pbData, ULONG cbData) = 0;
    virtual HRESULT STDMETHODCALLTYPE Start(IMFAsyncCallback* pCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop(void) = 0;
    virtual HRESULT STDMETHODCALLTYPE Remove(void) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** ppMediaSource) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCameraProperty(REFGUID propertySet, ULONG propertyId, ULONG propertyFlags,
                                                         void* propertyPayload, ULONG propertyPayloadLength,
                                                         void* data, ULONG dataLength, ULONG* dataWritten) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncEvent(REFGUID kseventSet, ULONG kseventId, ULONG kseventFlags,
                                                      HANDLE eventHandle, IMFCameraSyncObject** cameraSyncObject) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncSemaphore(REFGUID kseventSet, ULONG kseventId, ULONG kseventFlags,
                                                          HANDLE semaphoreHandle, LONG semaphoreAdjustment,
                                                          IMFCameraSyncObject** cameraSyncObject) = 0;
    virtual HRESULT STDMETHODCALLTYPE Shutdown(void) = 0;
};

typedef HRESULT (STDAPICALLTYPE* PFN_MFCreateVirtualCamera)(
    MFVirtualCameraType, MFVirtualCameraLifetime, MFVirtualCameraAccess, LPCWSTR friendlyName,
    LPCWSTR sourceId, const GUID* categories, ULONG categoryCount, IMFVirtualCamera** virtualCamera);
#endif

// GUID du SDK
static const GUID MF_VIRTUALCAMERA_ASSOCIATED_CAMERA_SOURCES_ =
    {0x1BB79E7C, 0x5D83, 0x438C, {0x94, 0xD8, 0xE5, 0xF0, 0xDF, 0x6D, 0x32, 0x79}};
static const GUID MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES_ =
    {0xF0273718, 0x4A4D, 0x4AC5, {0xA1, 0x5D, 0x30, 0x5E, 0xB5, 0xE9, 0x06, 0x67}};
static const IID IID_IKsControl_ =
    {0x28F54685, 0x06FD, 0x11D2, {0xB2, 0x7A, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};

// --- Projet ------------------------------------------------------------------
// CLSID de la source media « Facecam corrigee » (celui de l'essai, a retirer : {5F3A9C21-7D4E-4B8A-9E61-2C8F0B47D395})
static const GUID CLSID_FacecamVCam =
    {0xcccbee15, 0x27ea, 0x4b2e, {0xaa, 0x27, 0xf5, 0x0b, 0x10, 0x6c, 0x08, 0xfa}};
#define VCAM_CLSID_TEXTE L"{CCCBEE15-27EA-4B2E-AA27-F50B106C08FA}"
// Attribut maison : lien symbolique de la Facecam (secours si Windows ne fournit pas la camera)
static const GUID VCAM_FACECAM_SYMLINK =
    {0x8b1e4d72, 0x3c6a, 0x4f19, {0xa8, 0x2d, 0x5e, 0x97, 0x10, 0xc4, 0x6b, 0x3e}};
