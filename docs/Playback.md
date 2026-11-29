# Playback

`AudioPlayer` plays audio from an open reader through an audio backend. It lets you control playback, seek through a source, and check its current state.

## Opening a source

Create the backend and open the reader before opening the player. The reader must support seeking, and its format must match the format requested through `AudioStreamConfig`.

```cpp
using LuAudio::Audio::AudioPlayer;
using LuAudio::Audio::AudioStreamConfig;
using LuAudio::Audio::CreateBackend;
using LuAudio::Audio::WavFileReader;

auto backend = CreateBackend();
if (!backend) {
    return;
}

auto reader = std::make_unique<WavFileReader>();
auto result = reader->Open("hello.wav");

if (!result.Succeeded()) {
    std::cerr << result.Message() << '\n';
    return;
}

AudioStreamConfig config;
config.format = reader->Format();

AudioPlayer player{*backend};

result = player.Open(std::move(reader), config);
if (!result.Succeeded()) {
    std::cerr << result.Message() << '\n';
    return;
}
```

`Open` takes ownership of the reader. The player holds a reference to the backend, so the backend must outlive the player.

## Controlling playback

Call `Start` to begin playback.

```cpp
using LuAudio::Audio::Result;

Result result = player.Start();

if (!result.Succeeded()) {
    std::cerr << result.Message() << '\n';
}
```

`Pause` stops rendering while keeping the current source position. `Resume` continues playback from that position.

`Stop` also stops rendering, but doesn't mark the player as paused or reset its source position.

```cpp
player.Pause();
player.Resume();
player.Stop();
```

These operations return `Result`, so check their return values for errors.

If starting the backend fails, `Start` also attempts backend recovery. You can call `RecoverBackend` directly to retry opening the stream without reopening the reader. Recovery depends on backend support.

## Seeking

`Seek` requests an absolute position in source frames. `Rewind` requests a seek to frame zero.

```cpp
using LuAudio::Audio::Result;

Result result = player.Seek(48000);

if (!result.Succeeded()) {
    std::cerr << result.Message() << '\n';
}
```

Seek requests are applied at the beginning of a later audio block, not immediately. `RequestedPosition` returns the latest requested position, while `Position` returns the position currently applied to rendering.

Both positions are measured in frames.

## Playback status

Use these methods to inspect the player and its current source:

* `Position()` returns the current source position in frames.
* `RequestedPosition()` returns the latest requested seek position.
* `FrameCount()` returns the total number of frames in the source.
* `Format()` returns the source audio format.
* `EndOfFile()` reports whether the last rendered block reached the end of the source.
* `IsOpen()` checks whether a source is open.
* `IsPaused()` checks whether playback is paused.

Use `IsOpen()` when checking whether the player has an active source.

## Closing playback

Call `Close` to stop rendering, close the backend, and release the reader.

```cpp
player.Close();
```

The player also calls `Close` in its destructor. You only need to call it explicitly when you want to release the current source before destroying the player, such as when opening another source.
