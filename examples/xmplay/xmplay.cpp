/* Author: MikeEviscerate <cpe.bach03@proton.me> */

/* This program is free software. It comes without any warranty, to the
 * extent permitted by applicable law. You can redistribute it and/or
 * modify it under the terms of the Do What The Fuck You Want To Public
 * License, Version 2, as published by Sam Hocevar. See
 * http://sam.zoy.org/wtfpl/COPYING for more details. */

#define _CRT_SECURE_NO_WARNINGS

#if (defined(_MSC_VER) && (_MSC_VER >= 1900)) || (__cplusplus >= 201103L)
    #define SUPPORTS_MOVES
#endif



#include <Windows.h>
#include <mmsystem.h>

#if defined(_MSC_VER) && (_MSC_VER < 1300) && !defined(_WIN64)
    typedef DWORD DWORD_PTR;
#endif

#include <cstdio>
#include <cassert>

#include <xm.h>

#define OUTPUT_LOG(x) fputs(x "\n", stdout)
#define OUTPUT_ERROR(x) fputs(x "\n", stderr)



#define WP_CHUNK_SIZE 8192
#define WP_CHUNK_COUNT 20


class WinPlayer {
private:
    // This arrangement ensures no padding in 32 bit execs, and irrelevant padding in x64
    // Order chosen to minimise cache misses. Might just be premature optimisations

    HWAVEOUT hWaveOut;
    WAVEHDR* waveHeaders;                   // pointer to an array of WAVEHDR
    volatile LONG freeCount;
    uint8_t ck;                             // current chunk's index
    uint8_t _bits;
    uint16_t _channels;
    uint32_t _sampleRate;
    char (*chunkData)[WP_CHUNK_SIZE];       // pointer to an array of fixed-sized byte chunks 

public:
    WinPlayer(uint32_t sampleRate = 44100, uint16_t channels = 2, uint8_t bits = 16) :
        hWaveOut(NULL), waveHeaders(NULL), chunkData(NULL), ck(0), freeCount(WP_CHUNK_COUNT) {

        waveHeaders = new WAVEHDR[WP_CHUNK_COUNT];
        memset(waveHeaders, 0, sizeof(WAVEHDR) * WP_CHUNK_COUNT);

        chunkData = new char[WP_CHUNK_COUNT][WP_CHUNK_SIZE];

        for (int i = 0; i < WP_CHUNK_COUNT; i++) {
            waveHeaders[i].dwBufferLength = static_cast<DWORD>(WP_CHUNK_SIZE);
            waveHeaders[i].lpData = chunkData[i];
        }

        set(sampleRate, channels, bits);
    }

    // call it manually for reinits
    void set(uint32_t sampleRate, uint16_t channels, uint8_t bits) {
        assert(bits % 8 == 0); // making sure the audio data will be in bytes

        if (hWaveOut != NULL) {
            close();
        }
        _bits = bits;
        _channels = channels;
        _sampleRate = sampleRate;

    }


    bool open() {
        if (hWaveOut != NULL) {
            close();
        }

        // bit shifting n digits right is same as division by 2^n, but constant time 

        WAVEFORMATEX wfx;
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = _channels;
        wfx.nSamplesPerSec = _sampleRate;
        wfx.nAvgBytesPerSec = (_bits >> 3) * _channels * _sampleRate;
        wfx.nBlockAlign = (_bits >> 3) * _channels;
        wfx.wBitsPerSample = _bits;
        wfx.cbSize = 0;


        if (waveOutOpen(&hWaveOut, WAVE_MAPPER, &wfx, (DWORD_PTR)waveOutProc, 
            (DWORD_PTR)&freeCount, CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
            OUTPUT_ERROR("Error: Failed to open audio device!");
            return false;
        }
        OUTPUT_LOG("Audio device opened.");
        return true;
    }


    void play(void* audioData, size_t size) {
        assert(hWaveOut != NULL);
        assert(!((size != 0) && (audioData == NULL)));

        // David Overton's explanations and pseudocode assumed dwUser was a DWORD variable.
        // But we see it's actually DWORD_PTR. ABI may or may not have changed with Windows 
        // Looking online and checking, it works like regular integers, no pointer arithmetic.
        while (size > 0) {
            WAVEHDR& current = waveHeaders[ck];

            if (current.dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(hWaveOut, &current, sizeof(WAVEHDR));
            }

            // dwUser stores the total used space per chunk
            // will never underflow if dwUser was set to 0 in the constructor
            size_t bytesLeft = WP_CHUNK_SIZE - current.dwUser;

            // If there's space in the current free block 
            // (enough free space in the block for all the data left) 
            if (size < bytesLeft) {
                // Write all the data to the block
                memcpy(current.lpData + current.dwUser, audioData, size);
                current.dwUser = current.dwUser + size;

                // Exit the function
                return;
            }

            // Write as much data as is possible to fill the block
            if (bytesLeft > 0) {
                memcpy(current.lpData + current.dwUser, audioData, bytesLeft);
            }

            // Prepare the block
            waveOutPrepareHeader(hWaveOut, &current, sizeof(WAVEHDR));
            // Write it
            waveOutWrite(hWaveOut, &current, sizeof(WAVEHDR));

            // Decrement the free blocks counter
            InterlockedDecrement(const_cast<long*>(&freeCount));

            // Subtract however many bytes were written from the data available
            // Move these inside the if statement for reduced cache misses on crappier compilers? 
            audioData = reinterpret_cast<char*>(audioData) + bytesLeft;
            size = size - bytesLeft;

            // Wait for at least one block to become free
            while (freeCount < 1) {
                Sleep(10);
            }

            // Update the current block pointer
            // Well, no pointers to update since I used references /shrug
            ck++;
            ck = ck % WP_CHUNK_COUNT;
            waveHeaders[ck].dwUser = 0;
        }

        return;
    }

    void close() {
        assert(hWaveOut != NULL);

        while (freeCount < WP_CHUNK_COUNT) {
            Sleep(1);
        }
        for (int i = 0; i < WP_CHUNK_COUNT; i++) {
            if (waveHeaders[i].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(hWaveOut, &waveHeaders[i], sizeof(WAVEHDR));
            }
        }
        waveOutClose(hWaveOut);
        OUTPUT_LOG("Audio device closed.");
        hWaveOut = NULL;
    }
    ~WinPlayer() {
        if (hWaveOut != NULL) {
            close();
        }
        delete[] chunkData;
        delete[] waveHeaders;
    }


private:
    //our callback function, which I implemented as a static method for convenient namespacing reasons. 
    static void CALLBACK waveOutProc(HWAVEOUT hWaveOut, UINT uMsg, DWORD_PTR freeCountPtr, DWORD_PTR, DWORD_PTR) {
        switch (uMsg) {
        case WOM_DONE:
            InterlockedIncrement(reinterpret_cast<LONG*>(freeCountPtr));
            return;
        default:
            return;
        }
    }


private:
    // the class can't be copyable.
    WinPlayer(WinPlayer& x);
    WinPlayer& operator=(WinPlayer& x);

#ifdef SUPPORTS_MOVES
// the class is movable though. 
public:
    WinPlayer(WinPlayer&& other) noexcept {
        memcpy(this, &other, sizeof(WinPlayer));
        memset(&other, 0, sizeof(WinPlayer));
    }
    
    WinPlayer& operator=(WinPlayer&& other) noexcept {
        memcpy(this, &other, sizeof(WinPlayer));
        memset(&other, 0, sizeof(WinPlayer));
    }

#endif
};





int main(int argc, char* argv[]) {
    char* ctx_buf = NULL;
    xm_context_t* ctx = NULL;

    //8192 divided by 2 and 4
    const size_t buffer_count = WP_CHUNK_SIZE / sizeof(short);
    float * float_buffer = new float[buffer_count];
    short * short_buffer = new short[buffer_count];

    // for command line stuff
    const char* execName = strrchr(argv[0], '\\');
    execName = (execName == NULL) ? "xmplay" : execName + 1;

    if (argc <= 1) {
        fprintf(stderr, "Usage: %s audio.xm\n", execName);
        return 1;
    }


    // load our file 
    {
        FILE* fptr = fopen(argv[1], "rb");

        if (fptr == NULL) {
            fprintf(stderr, "%s: unable to open file '%s'\n", execName, argv[1]);
            return 1;
        }

        fseek(fptr, 0, SEEK_END);
        size_t xm_length = ftell(fptr);
        rewind(fptr);

        
        char* xm_data = new char[xm_length];
        fread(xm_data, 1, xm_length, fptr);
        fclose(fptr);

        // We can't use C++ new as the compiler has no idea of implementation details
        xm_prescan_data_t* p = (xm_prescan_data_t*) malloc(XM_PRESCAN_DATA_SIZE);
        if (!xm_prescan_module(xm_data, xm_length, p)) {
            fprintf(stderr, "%s: xm_prescan_module() failed\n", execName);
            return 1;
        }
        ctx_buf = new char[xm_size_for_context(p)];
        ctx = xm_create_context(ctx_buf, p, xm_data, xm_length);
        xm_set_sample_rate(ctx, 44100);
        
        free(p);
        delete[] xm_data;
    }



    WinPlayer player(44100, 2, 16);
    player.open();
    Sleep(10);


    while (!xm_get_loop_count(ctx)) {
        // since we are generating stereo data, LRLRLR...., we have to pass 
        // half the number of samples to be produced
        xm_generate_samples(ctx, float_buffer, buffer_count/2);
        
        for (int i = 0; i < buffer_count; i++) {
            // clamping to avoid clipping or glitches on Win98 fast math 
            float x = float_buffer[i] * 32768.0f;
            if (x > 32767.0f) { short_buffer[i] = 32767; }
            else if (x < -32768.0f) { short_buffer[i] = -32768; }
            else { short_buffer[i] = (short) x; }
        }

        player.play(short_buffer, WP_CHUNK_SIZE);
    }



    delete[] short_buffer;
    delete[] float_buffer;
    delete[] ctx_buf;
    return 0;
}

