import { renderMarkdown } from "./render-markdown.js";

const examples = [
    {
        title: "Play a WAV file",
        description: "Place hello.wav beside the program to play it through the default audio backend.",
        code: `
#include <iostream>
#include <memory>
#include <utility>

#include <LuAudio/LuAudio.h>

int main()
{
    using namespace LuAudio::Audio;

    auto backend = CreateBackend();
    if (!backend) {
        std::cerr << "No audio backend is available.\\n";
        return 1;
    }

    auto reader = std::make_unique<WavFileReader>();
    Result result = reader->Open("hello.wav");
    if (!result.Succeeded()) {
        std::cerr << result.Message() << '\\n';
        return 1;
    }

    AudioStreamConfig config;
    config.format = reader->Format();
    AudioPlayer player{*backend};

    result = player.Open(std::move(reader), config);
    if (!result.Succeeded()) {
        std::cerr << result.Message() << '\\n';
        return 1;
    }

    result = player.Start();
    if (!result.Succeeded()) {
        std::cerr << result.Message() << '\\n';
        return 1;
    }

    std::cout << "Playing. Press Enter to stop.\\n";
    std::cin.get();
}
`,
    },
    {
        title: "Render a WAV file offline",
        description: "Decode input.wav and write its audio frames to output.wav without opening an audio device.",
        code: `
#include <iostream>

#include <LuAudio/LuAudio.h>

int main()
{
    using namespace LuAudio::Audio;

    WavFileReader reader;
    Result result = reader.Open("input.wav");
    if (!result.Succeeded()) {
        std::cerr << result.Message() << '\\n';
        return 1;
    }

    WavFileWriter writer{"output.wav"};
    result = writer.Open(reader.Format());
    if (!result.Succeeded()) {
        std::cerr << result.Message() << '\\n';
        return 1;
    }

    result = OfflineRenderer::Render(reader, writer);
    if (!result.Succeeded()) {
        writer.Abort();
        std::cerr << result.Message() << '\\n';
        return 1;
    }

    result = writer.Finalize();
    if (!result.Succeeded()) {
        std::cerr << result.Message() << '\\n';
        return 1;
    }
}
`,
    },
];

const exampleList = document.querySelector("#code-example-list");

for (const example of examples) {
    const article = document.createElement("article");
    const heading = document.createElement("h3");
    const description = document.createElement("p");
    const code = document.createElement("div");

    article.className = "code-example";
    heading.textContent = example.title;
    description.textContent = example.description;
    code.innerHTML = await renderMarkdown(`\`\`\`cpp\n${example.code.trim()}\n\`\`\``);
    article.append(heading, description, code);
    exampleList.append(article);
}
