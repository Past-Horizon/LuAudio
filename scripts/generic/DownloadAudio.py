
from pathlib import Path
import yt_dlp

OUTPUT = Path("/home/katsu/Projects/LuAudio/tests/Audio")
OUTPUT.mkdir(parents=True, exist_ok=True)

TRACKS = [
    ("79vpLDbYc5w", "mp3"),
    ("mj9av_hGxPc", "vorbis"),
    ("CTmKrwFu7wg", "wav"),
]

for video_id, audio_format in TRACKS:
    print(f"\nDownloading {video_id} -> {audio_format}")

    options = {
        "format": "bestaudio/best",
        "outtmpl": str(OUTPUT / f"{video_id}.%(ext)s"),
        "noplaylist": True,
        "postprocessors": [
            {
                "key": "FFmpegExtractAudio",
                "preferredcodec": audio_format,
                "preferredquality": "0",
            }
        ],
    }

    with yt_dlp.YoutubeDL(options) as downloader:
        downloader.download([
            f"https://www.youtube.com/watch?v={video_id}"
        ])

print("\nAll downloads completed.")
