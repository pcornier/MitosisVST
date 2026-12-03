// Minimal WASAPI loopback recorder used to inspect MITOSIS' digital output.
// Not part of the normal build; compile manually with MinGW.
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <cstdio>
#include <cstdint>
#include <vector>

#define SAFE_RELEASE(p) do { if (p) { (p)->Release(); (p) = nullptr; } } while (0)

int main (int argc, char** argv)
{
    const int seconds = argc > 1 ? atoi (argv[1]) : 6;
    const char* path = argc > 2 ? argv[2] : "loopback.f32";

    CoInitializeEx (nullptr, COINIT_MULTITHREADED);

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr,
                                   CLSCTX_ALL, IID_PPV_ARGS (&enumerator));
    if (FAILED (hr)) { std::printf ("enumerator 0x%08lX\n", (unsigned long) hr); return 1; }

    IMMDevice* device = nullptr;
    hr = enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &device);
    if (FAILED (hr)) { std::printf ("endpoint 0x%08lX\n", (unsigned long) hr); return 1; }

    IAudioClient* client = nullptr;
    hr = device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client);
    if (FAILED (hr)) { std::printf ("activate 0x%08lX\n", (unsigned long) hr); return 1; }

    WAVEFORMATEX* mix = nullptr;
    hr = client->GetMixFormat (&mix);
    if (FAILED (hr)) { std::printf ("mixformat 0x%08lX\n", (unsigned long) hr); return 1; }

    std::printf ("rate=%lu channels=%u bits=%u block=%u\n",
                 (unsigned long) mix->nSamplesPerSec, mix->nChannels,
                 mix->wBitsPerSample, mix->nBlockAlign);

    hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                             AUDCLNT_STREAMFLAGS_LOOPBACK,
                             10000000, 0, mix, nullptr);
    if (FAILED (hr)) { std::printf ("init 0x%08lX\n", (unsigned long) hr); return 1; }

    IAudioCaptureClient* capture = nullptr;
    hr = client->GetService (__uuidof (IAudioCaptureClient), (void**) &capture);
    if (FAILED (hr)) { std::printf ("capture 0x%08lX\n", (unsigned long) hr); return 1; }

    FILE* file = std::fopen (path, "wb");
    if (file == nullptr) { std::printf ("cannot open output\n"); return 1; }

    client->Start();

    const DWORD start = GetTickCount();
    unsigned long long framesWritten = 0;

    while ((GetTickCount() - start) < (DWORD) (seconds * 1000))
    {
        UINT32 packet = 0;
        if (FAILED (capture->GetNextPacketSize (&packet)))
            break;

        while (packet > 0)
        {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED (capture->GetBuffer (&data, &frames, &flags, nullptr, nullptr)))
                break;

            const UINT32 bytes = frames * mix->nBlockAlign;
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0)
            {
                std::vector<BYTE> zeros (bytes, 0);
                std::fwrite (zeros.data(), 1, bytes, file);
            }
            else
            {
                std::fwrite (data, 1, bytes, file);
            }

            framesWritten += frames;
            capture->ReleaseBuffer (frames);

            if (FAILED (capture->GetNextPacketSize (&packet)))
                break;
        }

        Sleep (5);
    }

    client->Stop();
    std::fclose (file);

    std::printf ("frames=%llu seconds=%.3f\n", framesWritten,
                 (double) framesWritten / (double) mix->nSamplesPerSec);

    SAFE_RELEASE (capture);
    SAFE_RELEASE (client);
    SAFE_RELEASE (device);
    SAFE_RELEASE (enumerator);
    CoTaskMemFree (mix);
    CoUninitialize();
    return 0;
}
