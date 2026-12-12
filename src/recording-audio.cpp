/*
Capeesh Captions for OBS Studio
Copyright (C) 2026 Capeesh (https://capeesh.cc)

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include "recording-audio.hpp"

#include <vector>

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace capeesh {

namespace {

std::string ffmpegError(int code)
{
	char text[256] = {0};
	av_strerror(code, text, sizeof(text));

	return text;
}

/* Closes what was opened, whichever way extractAudio returns */
struct Contexts {
	AVFormatContext *in = nullptr;
	AVFormatContext *out = nullptr;
	AVPacket *packet = nullptr;

	~Contexts()
	{
		av_packet_free(&packet);
		if (out) {
			if (out->pb)
				avio_closep(&out->pb);
			avformat_free_context(out);
		}
		avformat_close_input(&in);
	}
};

} // namespace

RecordingAudio extractAudio(const std::string &recording, int stream, const std::string &output)
{
	RecordingAudio result;
	Contexts c;

	int code = avformat_open_input(&c.in, recording.c_str(), nullptr, nullptr);
	if (code < 0) {
		result.error = "Couldn't open the recording: " + ffmpegError(code);
		return result;
	}
	code = avformat_find_stream_info(c.in, nullptr);
	if (code < 0) {
		result.error = "Couldn't read the recording: " + ffmpegError(code);
		return result;
	}

	if (c.in->duration > 0)
		result.durationSeconds = (double)c.in->duration / AV_TIME_BASE;

	// The picture: its size and frame rate (the caption video is made to match)
	const int videoIndex = av_find_best_stream(c.in, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
	if (videoIndex >= 0) {
		AVStream *video = c.in->streams[videoIndex];
		result.width = video->codecpar->width;
		result.height = video->codecpar->height;
		const AVRational rate = av_guess_frame_rate(c.in, video, nullptr);
		if (rate.num > 0 && rate.den > 0)
			result.fps = std::to_string(rate.num) + "/" + std::to_string(rate.den);
	}

	// The audio streams, in file order (OBS writes the recorded tracks in order)
	std::vector<int> audio;
	for (unsigned i = 0; i < c.in->nb_streams; i++) {
		if (c.in->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
			audio.push_back((int)i);
	}
	result.audioStreams = (int)audio.size();
	if (audio.empty()) {
		result.error = "The recording has no sound to transcribe.";
		return result;
	}
	result.takenStream = stream >= 0 && stream < (int)audio.size() ? stream : 0;
	AVStream *source = c.in->streams[audio[(size_t)result.takenStream]];

	code = avformat_alloc_output_context2(&c.out, nullptr, "matroska", output.c_str());
	if (code < 0 || !c.out) {
		result.error = "Couldn't prepare the audio file: " + ffmpegError(code);
		return result;
	}
	AVStream *target = avformat_new_stream(c.out, nullptr);
	if (!target) {
		result.error = "Couldn't prepare the audio file.";
		return result;
	}
	code = avcodec_parameters_copy(target->codecpar, source->codecpar);
	if (code < 0) {
		result.error = "Couldn't copy the audio format: " + ffmpegError(code);
		return result;
	}
	target->codecpar->codec_tag = 0;
	target->time_base = source->time_base;

	code = avio_open(&c.out->pb, output.c_str(), AVIO_FLAG_WRITE);
	if (code < 0) {
		result.error = "Couldn't write the audio file: " + ffmpegError(code);
		return result;
	}
	code = avformat_write_header(c.out, nullptr);
	if (code < 0) {
		result.error = "Couldn't write the audio file: " + ffmpegError(code);
		return result;
	}

	c.packet = av_packet_alloc();
	if (!c.packet) {
		result.error = "Out of memory.";
		return result;
	}
	while ((code = av_read_frame(c.in, c.packet)) >= 0) {
		if (c.packet->stream_index == source->index) {
			av_packet_rescale_ts(c.packet, source->time_base, target->time_base);
			c.packet->stream_index = target->index;
			c.packet->pos = -1;
			code = av_interleaved_write_frame(c.out, c.packet);
			if (code < 0) {
				av_packet_unref(c.packet);
				result.error = "Couldn't write the audio: " + ffmpegError(code);
				return result;
			}
		}
		av_packet_unref(c.packet);
	}
	if (code != AVERROR_EOF) {
		result.error = "Couldn't read all of the recording: " + ffmpegError(code);
		return result;
	}

	code = av_write_trailer(c.out);
	if (code < 0) {
		result.error = "Couldn't finish the audio file: " + ffmpegError(code);
		return result;
	}

	result.ok = true;

	return result;
}

} // namespace capeesh
