# Introduction

Welcome to the documentation website for the LuAudio project. If you haven't read about it on the homepage, LuAudio is a cross-platform C++ audio engine for playing, processing, and rendering audio. Let's get you started with a hello world code snippet.

This will let you play back a WAV file.

Place a file named `hello.wav` in the directory where you run the program.

To follow best LuAudio practices, you should check the `Result` from each action that returns one, such as opening the reader or player and starting playback, and report any errors.

```cpp
#include <iostream>
#include <memory>
#include <utility>

#include <LuAudio/LuAudio.h>

int main()
{
    using namespace LuAudio::Audio;

    auto backend = CreateBackend();
    if (!backend) {
        std::cerr << "No audio backend is available.\n";
        return 1;
    }

    auto reader = std::make_unique<WavFileReader>();
    Result result = reader->Open("hello.wav");
    if (!result.Succeeded()) {
        std::cerr << "Could not open hello.wav: " << result.Message() << '\n';
        return 1;
    }

    AudioStreamConfig config;
    config.format = reader->Format();

    AudioPlayer player{*backend};
    result = player.Open(std::move(reader), config);
    if (!result.Succeeded()) {
        std::cerr << "Could not open the audio player: " << result.Message() << '\n';
        return 1;
    }

    result = player.Start();
    if (!result.Succeeded()) {
        std::cerr << "Could not start playback: " << result.Message() << '\n';
        return 1;
    }

    std::cout << "Playing hello.wav. Press Enter to stop.\n";
    std::cin.get();
    return 0;
}
```

This snippet uses the default audio backend for your platform. It keeps the player alive until you press Enter, then playback stops when the player is destroyed.
