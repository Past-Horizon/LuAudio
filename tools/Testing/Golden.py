#!/usr/bin/env python3
"""Create and check FFmpeg-backed LuAudio golden audio bundles."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, Iterator, Optional, Sequence


SCHEMA_VERSION = 1
REFERENCE_FILENAME = "reference.f32le"
MANIFEST_FILENAME = "manifest.json"
PCM_FORMAT = "float32le-interleaved"
PROCESS_TIMEOUT_SECONDS = 600
HASH_CHUNK_SIZE = 1024 * 1024
PCM_CHUNK_SIZE = 64 * 1024
DEFAULT_EMBED_LIMIT_MIB = 8


class GoldenError(Exception):
    """An expected input, tool, or bundle error."""


def _run(command: Sequence[str]) -> subprocess.CompletedProcess[str]:
    try:
        result = subprocess.run(
            list(command),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=PROCESS_TIMEOUT_SECONDS,
            check=False,
        )
    except FileNotFoundError as error:
        raise GoldenError(f"Required executable was not found: {command[0]}") from error
    except subprocess.TimeoutExpired as error:
        raise GoldenError(
            f"Command timed out after {PROCESS_TIMEOUT_SECONDS} seconds: {command[0]}"
        ) from error

    if result.returncode != 0:
        stderr = result.stderr.strip()
        if len(stderr) > 4000:
            stderr = stderr[-4000:]
        message = stderr or "No diagnostic output was provided."
        raise GoldenError(f"Command failed ({result.returncode}): {command[0]}\n{message}")
    return result


def _version(executable: str) -> str:
    output = _run([executable, "-version"]).stdout
    first_line = output.splitlines()[0].strip() if output.splitlines() else ""
    if not first_line:
        raise GoldenError(f"Unable to read version from {executable}")
    return first_line


def _probe(
    ffprobe: str, audio_path: Path, audio_stream: int
) -> Dict[str, Any]:
    if audio_stream < 0:
        raise GoldenError("Audio stream ordinal must be zero or greater.")
    if not audio_path.is_file():
        raise GoldenError(f"Audio file does not exist: {audio_path}")

    output = _run(
        [
            ffprobe,
            "-v",
            "error",
            "-select_streams",
            f"a:{audio_stream}",
            "-show_entries",
            "stream=index,codec_name,sample_rate,channels,channel_layout",
            "-of",
            "json",
            str(audio_path),
        ]
    ).stdout
    try:
        result = json.loads(output)
    except json.JSONDecodeError as error:
        raise GoldenError(f"ffprobe returned invalid JSON for {audio_path}") from error

    streams = result.get("streams", [])
    if not streams:
        raise GoldenError(
            f"No audio stream a:{audio_stream} was found in {audio_path}"
        )
    stream = streams[0]
    try:
        sample_rate = int(stream["sample_rate"])
        channels = int(stream["channels"])
        stream_index = int(stream["index"])
        codec_name = str(stream["codec_name"])
    except (KeyError, TypeError, ValueError) as error:
        raise GoldenError(
            f"ffprobe did not report a usable audio format for {audio_path}"
        ) from error

    if sample_rate <= 0 or channels <= 0:
        raise GoldenError(f"Audio stream has an invalid format: {audio_path}")

    channel_layout = stream.get("channel_layout")
    if not isinstance(channel_layout, str):
        channel_layout = None
    return {
        "audio_stream": audio_stream,
        "stream_index": stream_index,
        "codec_name": codec_name,
        "sample_rate": sample_rate,
        "channels": channels,
        "channel_layout": channel_layout,
    }


def _decode(
    ffmpeg: str, audio_path: Path, audio_stream: int, output_path: Path
) -> None:
    _run(
        [
            ffmpeg,
            "-nostdin",
            "-v",
            "error",
            "-i",
            str(audio_path),
            "-map",
            f"0:a:{audio_stream}",
            "-vn",
            "-sn",
            "-dn",
            "-c:a",
            "pcm_f32le",
            "-f",
            "f32le",
            "-n",
            str(output_path),
        ]
    )


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    try:
        with path.open("rb") as source:
            while True:
                chunk = source.read(HASH_CHUNK_SIZE)
                if not chunk:
                    break
                digest.update(chunk)
    except OSError as error:
        raise GoldenError(f"Unable to read {path}: {error}") from error
    return digest.hexdigest()


def _file_size(path: Path) -> int:
    try:
        return path.stat().st_size
    except OSError as error:
        raise GoldenError(f"Unable to inspect {path}: {error}") from error


def _load_manifest(bundle: Path) -> Dict[str, Any]:
    manifest_path = bundle / MANIFEST_FILENAME
    try:
        with manifest_path.open("r", encoding="utf-8") as manifest_file:
            manifest = json.load(manifest_file)
    except (OSError, json.JSONDecodeError) as error:
        raise GoldenError(f"Unable to read bundle manifest {manifest_path}: {error}") from error
    if not isinstance(manifest, dict):
        raise GoldenError(f"Bundle manifest must contain a JSON object: {manifest_path}")
    schema_version = manifest.get("schema_version")
    if (
        not isinstance(schema_version, int)
        or isinstance(schema_version, bool)
        or schema_version != SCHEMA_VERSION
    ):
        raise GoldenError(
            f"Unsupported bundle schema version in {manifest_path}: "
            f"{schema_version!r}"
        )

    audio_format = manifest.get("format")
    reference = manifest.get("reference")
    source = manifest.get("source")
    stream = manifest.get("stream")
    frames = manifest.get("frames")
    if (
        not isinstance(audio_format, dict)
        or not isinstance(reference, dict)
        or not isinstance(source, dict)
        or not isinstance(stream, dict)
    ):
        raise GoldenError(f"Bundle manifest is missing required metadata: {manifest_path}")
    if audio_format.get("sample_type") != PCM_FORMAT:
        raise GoldenError(f"Unsupported PCM format in {manifest_path}")
    if not isinstance(frames, int) or isinstance(frames, bool) or frames <= 0:
        raise GoldenError(f"Invalid frame count in {manifest_path}")
    storage = reference.get("storage", "embedded")
    if storage not in ("embedded", "regenerated"):
        raise GoldenError(f"Unsupported reference storage mode in {manifest_path}")
    expected_filename = REFERENCE_FILENAME if storage == "embedded" else None
    if reference.get("file", REFERENCE_FILENAME) != expected_filename:
        raise GoldenError(f"Unexpected reference filename in {manifest_path}")
    for metadata, fields, label in (
        (source, ("name", "sha256"), "source"),
        (reference, ("sha256",), "reference"),
    ):
        if any(not isinstance(metadata.get(field), str) for field in fields):
            raise GoldenError(f"Invalid {label} metadata in {manifest_path}")
        checksum = metadata["sha256"]
        if len(checksum) != 64:
            raise GoldenError(f"Invalid {label} SHA-256 checksum in {manifest_path}")
        try:
            bytes.fromhex(checksum)
        except ValueError as error:
            raise GoldenError(
                f"Invalid {label} SHA-256 checksum in {manifest_path}"
            ) from error
    audio_stream = stream.get("audio_stream")
    if (
        not isinstance(audio_stream, int)
        or isinstance(audio_stream, bool)
        or audio_stream < 0
    ):
        raise GoldenError(f"Invalid audio stream ordinal in {manifest_path}")
    for field in ("sample_rate", "channels"):
        value = audio_format.get(field)
        if not isinstance(value, int) or isinstance(value, bool) or value <= 0:
            raise GoldenError(f"Invalid {field} in {manifest_path}")
    if not isinstance(reference.get("sha256"), str):
        raise GoldenError(f"Invalid reference checksum in {manifest_path}")

    return manifest


def _verify_bundle(bundle: Path) -> Dict[str, Any]:
    if not bundle.is_dir():
        raise GoldenError(f"Golden bundle directory does not exist: {bundle}")
    manifest = _load_manifest(bundle)
    reference_path = bundle / REFERENCE_FILENAME
    expected_bytes = (
        manifest["frames"] * manifest["format"]["channels"] * 4
    )
    reference_bytes = manifest["reference"].get("bytes")
    if (
        not isinstance(reference_bytes, int)
        or isinstance(reference_bytes, bool)
        or reference_bytes <= 0
        or reference_bytes != expected_bytes
    ):
        raise GoldenError(f"Invalid reference byte count in {bundle / MANIFEST_FILENAME}.")
    if manifest["reference"].get("storage", "embedded") == "embedded":
        actual_bytes = _file_size(reference_path)
        if actual_bytes != expected_bytes or actual_bytes != reference_bytes:
            raise GoldenError(
                f"Reference PCM has {actual_bytes} bytes; expected "
                f"{expected_bytes} bytes from format metadata."
            )
        if _sha256(reference_path) != manifest["reference"]["sha256"]:
            raise GoldenError(f"Reference PCM checksum does not match: {reference_path}")
    elif reference_path.exists():
        raise GoldenError(
            f"Regenerated reference bundle unexpectedly contains {reference_path.name}."
        )
    return manifest


def _validate_source(source: Path, manifest: Dict[str, Any]) -> None:
    if not source.is_file():
        raise GoldenError(f"Source audio file does not exist: {source}")
    if _sha256(source) != manifest["source"]["sha256"]:
        raise GoldenError(f"Source audio checksum does not match the bundle: {source}")


def _decode_and_verify_reference(
    ffmpeg: str,
    source: Path,
    manifest: Dict[str, Any],
    output_path: Path,
) -> None:
    audio_stream = manifest["stream"]["audio_stream"]
    _decode(ffmpeg, source, audio_stream, output_path)
    expected_bytes = manifest["reference"]["bytes"]
    actual_bytes = _file_size(output_path)
    if actual_bytes != expected_bytes:
        raise GoldenError(
            f"Regenerated reference has {actual_bytes} bytes; expected {expected_bytes}."
        )
    if _sha256(output_path) != manifest["reference"]["sha256"]:
        raise GoldenError(
            "FFmpeg's decoded PCM differs from the golden reference; "
            "check the FFmpeg version and decoding environment."
        )


def _decode_with_luaudio(
    executable: Path, source: Path, output_path: Path
) -> Dict[str, Any]:
    result = _run([str(executable), str(source), str(output_path)])
    try:
        metadata = json.loads(result.stdout)
    except json.JSONDecodeError as error:
        raise GoldenError("LuAudio decoder returned invalid metadata JSON.") from error
    if not isinstance(metadata, dict):
        raise GoldenError("LuAudio decoder metadata must be a JSON object.")

    sample_rate = metadata.get("sample_rate")
    channels = metadata.get("channels")
    frames = metadata.get("frames")
    if metadata.get("sample_type") != PCM_FORMAT:
        raise GoldenError("LuAudio decoder returned an unsupported PCM sample type.")
    for field, value in (
        ("sample_rate", sample_rate),
        ("channels", channels),
        ("frames", frames),
    ):
        if not isinstance(value, int) or isinstance(value, bool) or value <= 0:
            raise GoldenError(f"LuAudio decoder returned invalid {field} metadata.")
    expected_bytes = frames * channels * 4
    actual_bytes = _file_size(output_path)
    if actual_bytes != expected_bytes:
        raise GoldenError(
            f"LuAudio decoder wrote {actual_bytes} PCM bytes; metadata reports "
            f"{expected_bytes}."
        )
    return metadata


def _create(args: argparse.Namespace) -> Dict[str, Any]:
    source = args.input.expanduser().resolve()
    bundle = args.bundle.expanduser().resolve()
    if not source.is_file():
        raise GoldenError(f"Audio file does not exist: {source}")
    if bundle.exists() or bundle.is_symlink():
        raise GoldenError(f"Bundle path already exists; refusing to overwrite: {bundle}")

    audio_stream = _probe(args.ffprobe, source, args.stream)
    source_sha256 = _sha256(source)
    ffmpeg_version = _version(args.ffmpeg)
    ffprobe_version = _version(args.ffprobe)
    bundle.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(
        tempfile.mkdtemp(prefix=f".{bundle.name}.", dir=str(bundle.parent))
    )
    try:
        reference_path = staging / REFERENCE_FILENAME
        _decode(args.ffmpeg, source, args.stream, reference_path)
        if _sha256(source) != source_sha256:
            raise GoldenError("Source audio changed while the golden reference was generated.")
        byte_count = _file_size(reference_path)
        frame_bytes = audio_stream["channels"] * 4
        if byte_count == 0 or byte_count % frame_bytes != 0:
            raise GoldenError("FFmpeg produced empty or incomplete interleaved PCM.")
        frames = byte_count // frame_bytes
        reference_sha256 = _sha256(reference_path)
        storage = (
            "embedded"
            if byte_count <= args.embed_limit_mib * 1024 * 1024
            else "regenerated"
        )
        if storage == "regenerated":
            reference_path.unlink()
        manifest = {
            "schema_version": SCHEMA_VERSION,
            "source": {
                "name": source.name,
                "sha256": source_sha256,
            },
            "stream": audio_stream,
            "format": {
                "sample_type": PCM_FORMAT,
                "sample_rate": audio_stream["sample_rate"],
                "channels": audio_stream["channels"],
                "channel_layout": audio_stream["channel_layout"],
            },
            "frames": frames,
            "duration_seconds": frames / audio_stream["sample_rate"],
            "oracle": {
                "name": "FFmpeg",
                "ffmpeg_version": ffmpeg_version,
                "ffprobe_version": ffprobe_version,
            },
            "reference": {
                "storage": storage,
                "file": REFERENCE_FILENAME if storage == "embedded" else None,
                "bytes": byte_count,
                "sha256": reference_sha256,
            },
        }
        manifest_path = staging / MANIFEST_FILENAME
        with manifest_path.open("w", encoding="utf-8", newline="\n") as manifest_file:
            json.dump(manifest, manifest_file, indent=2, sort_keys=True, allow_nan=False)
            manifest_file.write("\n")

        if bundle.exists() or bundle.is_symlink():
            raise GoldenError(f"Bundle path appeared during creation: {bundle}")
        staging.rename(bundle)
    except OSError as error:
        raise GoldenError(f"Unable to create golden bundle {bundle}: {error}") from error
    finally:
        if staging.exists():
            shutil.rmtree(staging)

    return {
        "status": "passed",
        "bundle": str(bundle),
        "frames": frames,
        "sample_rate": audio_stream["sample_rate"],
        "channels": audio_stream["channels"],
        "reference_storage": storage,
        "reference_sha256": reference_sha256,
    }


def _verify(args: argparse.Namespace) -> Dict[str, Any]:
    bundle = args.bundle.expanduser().resolve()
    manifest = _verify_bundle(bundle)
    source_checked = False
    reference_pcm_checked = manifest["reference"].get("storage", "embedded") == "embedded"
    if not reference_pcm_checked and args.source is None:
        raise GoldenError(
            "This bundle stores a reference hash instead of PCM; "
            "provide its original fixture with --source."
        )
    if args.source is not None:
        source = args.source.expanduser().resolve()
        _validate_source(source, manifest)
        source_checked = True
        if not reference_pcm_checked:
            with tempfile.TemporaryDirectory(prefix="luaudio-golden-") as temporary_directory:
                _decode_and_verify_reference(
                    args.ffmpeg,
                    source,
                    manifest,
                    Path(temporary_directory) / REFERENCE_FILENAME,
                )
            reference_pcm_checked = True
    return {
        "status": "passed",
        "bundle": str(bundle),
        "source_checked": source_checked,
        "reference_pcm_checked": reference_pcm_checked,
        "frames": manifest["frames"],
        "reference_sha256": manifest["reference"]["sha256"],
    }


def _float_samples(path: Path) -> Iterator[float]:
    try:
        with path.open("rb") as pcm_file:
            while True:
                chunk = pcm_file.read(PCM_CHUNK_SIZE)
                if not chunk:
                    break
                aligned_size = len(chunk) - (len(chunk) % 4)
                for (sample,) in struct.iter_unpack("<f", chunk[:aligned_size]):
                    yield sample
    except OSError as error:
        raise GoldenError(f"Unable to read PCM file {path}: {error}") from error


def _compare_samples(
    reference_path: Path, actual_path: Path, channels: int
) -> Dict[str, Any]:
    max_absolute_error = 0.0
    total_absolute_error = 0.0
    error_power = 0.0
    reference_power = 0.0
    compared_samples = 0
    nonfinite_samples = 0
    max_error_sample = 0

    for sample_index, pair in enumerate(
        zip(_float_samples(reference_path), _float_samples(actual_path))
    ):
        reference, actual = pair
        if not math.isfinite(reference) or not math.isfinite(actual):
            nonfinite_samples += 1
            continue
        difference = abs(reference - actual)
        if difference > max_absolute_error:
            max_absolute_error = difference
            max_error_sample = sample_index
        total_absolute_error += difference
        error_power += difference * difference
        reference_power += reference * reference
        compared_samples += 1

    rms_error = math.sqrt(error_power / compared_samples) if compared_samples else 0.0
    reference_rms = (
        math.sqrt(reference_power / compared_samples) if compared_samples else 0.0
    )
    if error_power == 0.0:
        snr_db: Optional[float] = None
    elif reference_power == 0.0:
        snr_db = None
    else:
        snr_db = 10.0 * math.log10(reference_power / error_power)

    return {
        "compared_samples": compared_samples,
        "compared_frames": compared_samples // channels,
        "max_absolute_error": max_absolute_error,
        "mean_absolute_error": (
            total_absolute_error / compared_samples if compared_samples else 0.0
        ),
        "rms_error": rms_error,
        "reference_rms": reference_rms,
        "snr_db": snr_db,
        "max_error_frame": max_error_sample // channels,
        "max_error_channel": max_error_sample % channels,
        "nonfinite_samples": nonfinite_samples,
    }


def _compare(args: argparse.Namespace) -> Dict[str, Any]:
    bundle = args.bundle.expanduser().resolve()
    actual = args.actual.expanduser().resolve()
    manifest = _verify_bundle(bundle)
    if not actual.is_file():
        raise GoldenError(f"Actual audio file does not exist: {actual}")

    storage = manifest["reference"].get("storage", "embedded")
    source = args.source.expanduser().resolve() if args.source is not None else None
    if source is not None:
        _validate_source(source, manifest)
    elif storage == "regenerated":
        raise GoldenError(
            "This bundle stores a reference hash instead of PCM; "
            "provide its original fixture with --source."
        )

    reference_format = manifest["format"]
    stream_ordinal = (
        args.stream
        if args.stream is not None
        else manifest["stream"]["audio_stream"]
    )
    if args.luaudio_decoder is not None and stream_ordinal != 0:
        raise GoldenError(
            "--luaudio-decoder currently supports only the first audio stream."
        )
    actual_stream = _probe(args.ffprobe, actual, stream_ordinal)
    mismatches = []
    for field in ("sample_rate", "channels"):
        if actual_stream[field] != reference_format[field]:
            mismatches.append(
                f"{field}: expected {reference_format[field]}, got {actual_stream[field]}"
            )
    expected_layout = reference_format.get("channel_layout")
    actual_layout = actual_stream.get("channel_layout")
    if (
        expected_layout is not None
        and actual_layout is not None
        and expected_layout != actual_layout
    ):
        mismatches.append(
            f"channel_layout: expected {expected_layout}, got {actual_layout}"
        )
    if mismatches:
        return {
            "status": "failed",
            "bundle": str(bundle),
            "actual": str(actual),
            "alignment": "direct (zero offset)",
            "format_mismatches": mismatches,
        }

    with tempfile.TemporaryDirectory(prefix="luaudio-golden-") as temporary_directory:
        temporary_directory_path = Path(temporary_directory)
        actual_pcm = temporary_directory_path / "actual.f32le"
        if storage == "embedded":
            reference_pcm = bundle / REFERENCE_FILENAME
        else:
            if source is None:
                raise GoldenError(
                    "This bundle stores a reference hash instead of PCM; "
                    "provide its original fixture with --source."
                )
            reference_pcm = temporary_directory_path / REFERENCE_FILENAME
            _decode_and_verify_reference(
                args.ffmpeg, source, manifest, reference_pcm
            )
        decoder_name = "FFmpeg"
        if args.luaudio_decoder is not None:
            native_metadata = _decode_with_luaudio(
                args.luaudio_decoder.expanduser().resolve(), actual, actual_pcm
            )
            decoder_name = "LuAudio"
            actual_frames = native_metadata["frames"]
            native_mismatches = []
            for field in ("sample_rate", "channels"):
                if native_metadata[field] != reference_format[field]:
                    native_mismatches.append(
                        f"{field}: expected {reference_format[field]}, "
                        f"got {native_metadata[field]}"
                    )
            if native_mismatches:
                return {
                    "status": "failed",
                    "bundle": str(bundle),
                    "actual": str(actual),
                    "actual_decoder": decoder_name,
                    "format_mismatches": native_mismatches,
                }
        else:
            _decode(args.ffmpeg, actual, stream_ordinal, actual_pcm)
            frame_bytes = reference_format["channels"] * 4
            actual_bytes = _file_size(actual_pcm)
            if actual_bytes % frame_bytes != 0:
                raise GoldenError(
                    "FFmpeg produced incomplete interleaved PCM for actual audio."
                )
            actual_frames = actual_bytes // frame_bytes
        metrics = _compare_samples(
            reference_pcm, actual_pcm, reference_format["channels"]
        )

    expected_frames = manifest["frames"]
    frame_count_matches = expected_frames == actual_frames
    passed = (
        frame_count_matches
        and metrics["nonfinite_samples"] == 0
        and metrics["max_absolute_error"] <= args.max_absolute_error
        and (
            args.min_snr_db is None
            or metrics["snr_db"] is None
            or metrics["snr_db"] >= args.min_snr_db
        )
    )
    if args.min_snr_db is not None and metrics["snr_db"] is None:
        passed = passed and metrics["max_absolute_error"] == 0.0

    return {
        "status": "passed" if passed else "failed",
        "bundle": str(bundle),
        "actual": str(actual),
        "actual_decoder": decoder_name,
        "reference_storage": storage,
        "alignment": "direct (zero offset)",
        "expected_frames": expected_frames,
        "actual_frames": actual_frames,
        "frame_count_matches": frame_count_matches,
        "max_absolute_error_tolerance": args.max_absolute_error,
        "minimum_snr_db": args.min_snr_db,
        "metrics": metrics,
        "oracle": {
            "name": "FFmpeg",
            "ffmpeg_version": _version(args.ffmpeg),
        },
    }


def _nonnegative_float(value: str) -> float:
    try:
        parsed = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("must be a number") from error
    if not math.isfinite(parsed) or parsed < 0:
        raise argparse.ArgumentTypeError("must be a finite number greater than or equal to zero")
    return parsed


def _nonnegative_int(value: str) -> int:
    try:
        parsed = int(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("must be an integer") from error
    if parsed < 0:
        raise argparse.ArgumentTypeError("must be zero or greater")
    return parsed


def _finite_float(value: str) -> float:
    try:
        parsed = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("must be a number") from error
    if not math.isfinite(parsed):
        raise argparse.ArgumentTypeError("must be finite")
    return parsed


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Create, validate, and compare LuAudio golden audio bundles."
    )
    subparsers = parser.add_subparsers(dest="command", required=True)

    def add_tool_paths(subparser: argparse.ArgumentParser) -> None:
        subparser.add_argument(
            "--ffmpeg", default=os.environ.get("FFMPEG", "ffmpeg"),
            help="FFmpeg executable (default: FFMPEG environment variable or ffmpeg).",
        )
        subparser.add_argument(
            "--ffprobe", default=os.environ.get("FFPROBE", "ffprobe"),
            help="ffprobe executable (default: FFPROBE environment variable or ffprobe).",
        )

    create_parser = subparsers.add_parser("create", help="Create a golden bundle.")
    create_parser.add_argument("input", type=Path, help="Input audio file.")
    create_parser.add_argument("bundle", type=Path, help="Output bundle directory.")
    create_parser.add_argument(
        "--stream", type=int, default=0, help="Audio stream ordinal (default: 0)."
    )
    create_parser.add_argument(
        "--embed-limit-mib",
        type=_nonnegative_int,
        default=DEFAULT_EMBED_LIMIT_MIB,
        help=(
            "Embed decoded PCM only when it is this size or smaller "
            f"(default: {DEFAULT_EMBED_LIMIT_MIB} MiB)."
        ),
    )
    add_tool_paths(create_parser)
    create_parser.set_defaults(run=_create)

    verify_parser = subparsers.add_parser("verify", help="Verify bundle integrity.")
    verify_parser.add_argument("bundle", type=Path, help="Golden bundle directory.")
    verify_parser.add_argument(
        "--source", type=Path, help="Also verify the original source audio file."
    )
    add_tool_paths(verify_parser)
    verify_parser.set_defaults(run=_verify)

    compare_parser = subparsers.add_parser(
        "compare",
        help="Compare PCM samples directly against a bundle (zero-offset only).",
    )
    compare_parser.add_argument("bundle", type=Path, help="Golden bundle directory.")
    compare_parser.add_argument("actual", type=Path, help="Audio file to decode and compare.")
    compare_parser.add_argument(
        "--source",
        type=Path,
        help="Original fixture required when the bundle regenerates its reference PCM.",
    )
    compare_parser.add_argument(
        "--luaudio-decoder",
        type=Path,
        help="Native LuAudio decoder executable to compare against the FFmpeg reference.",
    )
    compare_parser.add_argument(
        "--stream",
        type=int,
        help="Audio stream ordinal in actual audio (default: bundle stream ordinal).",
    )
    compare_parser.add_argument(
        "--max-absolute-error",
        type=_nonnegative_float,
        default=0.0,
        help="Maximum allowed absolute sample error (default: 0, exact match).",
    )
    compare_parser.add_argument(
        "--min-snr-db",
        type=_finite_float,
        help="Minimum required signal-to-noise ratio in dB.",
    )
    add_tool_paths(compare_parser)
    compare_parser.set_defaults(run=_compare)

    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = _build_parser().parse_args(argv)
    try:
        result = args.run(args)
    except (GoldenError, OSError) as error:
        print(
            json.dumps({"status": "failed", "error": str(error)}, indent=2),
            file=sys.stderr,
        )
        return 1

    print(json.dumps(result, indent=2, allow_nan=False))
    return 0 if result.get("status") == "passed" else 1


if __name__ == "__main__":
    raise SystemExit(main())
