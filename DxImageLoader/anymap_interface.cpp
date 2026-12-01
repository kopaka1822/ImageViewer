#include "pch.h"
#include "anymap_interface.h"
#include "interface.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace
{
	class AnyMapReader
	{
	public:
		explicit AnyMapReader(std::istream& stream)
			:
			m_stream(stream)
		{
		}

		std::string readToken()
		{
			std::string token;
			char c = 0;

			while (m_stream.get(c))
			{
				if (std::isspace(static_cast<unsigned char>(c)))
					continue;

				if (c == '#')
				{
					m_stream.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
					continue;
				}

				token.push_back(c);
				break;
			}

			if (token.empty())
				throw std::runtime_error("unexpected end of anymap header");

			while (m_stream.get(c))
			{
				if (std::isspace(static_cast<unsigned char>(c)))
					break;

				if (c == '#')
				{
					m_stream.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
					break;
				}

				token.push_back(c);
			}

			return token;
		}

		void consumeBinarySeparator()
		{
			char c = 0;
			if (!m_stream.get(c) || !std::isspace(static_cast<unsigned char>(c)))
				throw std::runtime_error("invalid binary anymap header");

			if (c == '\r' && m_stream.peek() == '\n')
				m_stream.get();
		}

		std::istream& stream()
		{
			return m_stream;
		}

	private:
		std::istream& m_stream;
	};

	uint32_t parseUnsigned(const std::string& value, const char* name)
	{
		size_t position = 0;
		const auto result = std::stoull(value, &position);

		if (position != value.size() ||
			result > std::numeric_limits<uint32_t>::max())
		{
			throw std::runtime_error(std::string("invalid ") + name);
		}

		return static_cast<uint32_t>(result);
	}

	uint8_t scaleToByte(uint32_t value, uint32_t maxValue)
	{
		return static_cast<uint8_t>(
			(std::uint64_t(value) * 255u + maxValue / 2u) / maxValue);
	}

	uint32_t scaleFromByte(uint8_t value, uint32_t maxValue)
	{
		return static_cast<uint32_t>(
			(std::uint32_t(value) * maxValue + 127u) / 255u);
	}

	float readSample(
		AnyMapReader& reader,
		bool binary,
		uint32_t maxValue)
	{
		uint32_t value = 0;

		if (!binary)
		{
			value = parseUnsigned(reader.readToken(), "sample value");
		}
		else if (maxValue < 256)
		{
			char sample = 0;
			if (!reader.stream().get(sample))
				throw std::runtime_error("unexpected end of anymap data");

			value = static_cast<uint8_t>(sample);
		}
		else if (maxValue <= 65535)
		{
			char high = 0;
			char low = 0;

			if (!reader.stream().get(high) ||
				!reader.stream().get(low))
			{
				throw std::runtime_error("unexpected end of anymap data");
			}

			value =
				(static_cast<uint32_t>(static_cast<uint8_t>(high)) << 8u) |
				static_cast<uint32_t>(static_cast<uint8_t>(low));
		}
		else
		{
			char byte0 = 0;
			char byte1 = 0;
			char byte2 = 0;
			char byte3 = 0;

			if (!reader.stream().get(byte0) ||
				!reader.stream().get(byte1) ||
				!reader.stream().get(byte2) ||
				!reader.stream().get(byte3))
			{
				throw std::runtime_error("unexpected end of anymap data");
			}

			value =
				(static_cast<uint32_t>(static_cast<uint8_t>(byte0)) << 24u) |
				(static_cast<uint32_t>(static_cast<uint8_t>(byte1)) << 16u) |
				(static_cast<uint32_t>(static_cast<uint8_t>(byte2)) << 8u) |
				static_cast<uint32_t>(static_cast<uint8_t>(byte3));
		}

		if (value > maxValue)
			throw std::runtime_error("sample value exceeds maxval");

		return static_cast<float>(value) / static_cast<float>(maxValue);
	}

	uint8_t readBit(AnyMapReader& reader, uint32_t x)
	{
		const auto byte = static_cast<uint8_t>(reader.stream().peek());

		if (x % 8u == 0u)
		{
			char value = 0;
			if (!reader.stream().get(value))
				throw std::runtime_error("unexpected end of PBM data");

			reader.stream().putback(value);
		}

		const auto current = static_cast<uint8_t>(reader.stream().peek());
		const auto bit = static_cast<uint8_t>((current >> (7u - (x % 8u))) & 1u);

		if (x % 8u == 7u)
			reader.stream().get();

		return bit;
	}

	bool isFormat(gli::format format, gli::format first, gli::format second)
	{
		return format == first || format == second;
	}
}

std::unique_ptr<image::IImage> anymap_load(const char* filename)
{
	std::ifstream file(filename, std::ios::binary);
	if (!file)
		throw std::runtime_error("could not open anymap file");

	AnyMapReader reader(file);
	const auto magic = reader.readToken();

	const bool binary = magic == "P4" || magic == "P5" || magic == "P6";
	const bool pbm = magic == "P1" || magic == "P4";
	const bool pgm = magic == "P2" || magic == "P5";
	const bool ppm = magic == "P3" || magic == "P6";

	if (!pbm && !pgm && !ppm)
		throw std::runtime_error("unsupported anymap format. Only P1-P6 are supported");

	const auto width = parseUnsigned(reader.readToken(), "width");
	const auto height = parseUnsigned(reader.readToken(), "height");

	if (width == 0 || height == 0)
		throw std::runtime_error("anymap dimensions must be greater than zero");

	uint32_t maxValue = 1; // max value for PBM is 1 (it is a binary bitmap)
	if (!pbm)
	{
		maxValue = parseUnsigned(reader.readToken(), "maxval");
		if (maxValue == 0)
			throw std::runtime_error("anymap maxval must be greater than zero");
	}

	if (binary)
		reader.consumeBinarySeparator();

	gli::format originalFormat;

	if (pbm || pgm)
	{
		if (maxValue <= 255)
			originalFormat = gli::FORMAT_R8_UNORM_PACK8;
		else if (maxValue <= 65535)
			originalFormat = gli::FORMAT_R16_UNORM_PACK16;
		else
			originalFormat = gli::FORMAT_R32_UINT_PACK32;
	}
	else
	{
		if (maxValue <= 255)
			originalFormat = gli::FORMAT_RGB8_UNORM_PACK8;
		else if (maxValue <= 65535)
			originalFormat = gli::FORMAT_RGB16_UNORM_PACK16;
		else
			originalFormat = gli::FORMAT_RGB32_UINT_PACK32;
	}

	auto result = std::make_unique<image::SimpleImage>(
		originalFormat,
		gli::FORMAT_RGBA32_SFLOAT_PACK32,
		width,
		height,
		4 * sizeof(float));

	size_t size = 0;
	auto data = reinterpret_cast<float*>(result->getData(0, 0, size));

	for (uint32_t y = 0; y < height; ++y)
	{
		for (uint32_t x = 0; x < width; ++x)
		{
			auto pixel = data + (size_t(y) * width + x) * 4;

			if (pbm)
			{
				float value = 0.0f;

				if (binary)
				{
					// PBM stores black as 1 and white as 0.
					value = readBit(reader, x) == 0 ? 1.0f : 0.0f;
				}
				else
				{
					const auto bit = parseUnsigned(reader.readToken(), "PBM sample");

					if (bit > 1)
						throw std::runtime_error("PBM samples must be 0 or 1");

					value = bit == 0 ? 1.0f : 0.0f;
				}

				pixel[0] = value;
				pixel[1] = value;
				pixel[2] = value;
			}
			else if (pgm)
			{
				const auto value = readSample(reader, binary, maxValue);

				pixel[0] = value;
				pixel[1] = value;
				pixel[2] = value;
			}
			else
			{
				pixel[0] = readSample(reader, binary, maxValue);
				pixel[1] = readSample(reader, binary, maxValue);
				pixel[2] = readSample(reader, binary, maxValue);
			}

			pixel[3] = 1.0f; // alpha always 1.0
		}

		if (binary && pbm && width % 8u != 0u)
			reader.stream().get();

		set_progress((y * 100) / height);
	}

	return result;
}

std::vector<uint32_t> anymap_get_export_formats(const char* extension)
{
	const std::string ext = extension;

	if (ext == "pbm")
	{
		return {
			gli::FORMAT_R8_UNORM_PACK8
		};
	}

	if (ext == "pgm")
	{
		return {
			gli::FORMAT_R8_UNORM_PACK8,
			gli::FORMAT_R16_UNORM_PACK16
		};
	}

	if (ext == "ppm")
	{
		return {
			gli::FORMAT_RGB8_UNORM_PACK8,
			gli::FORMAT_RGB16_UNORM_PACK16
		};
	}

	return {};
}

void anymap_save(const char* filename, const image::IImage* image, uint32_t format)
{
	if (image->getNumLayers() != 1 ||
		image->getNumMipmaps() != 1 ||
		image->getDepth(0) != 1)
	{
		throw std::runtime_error("anymap export requires a single 2D image");
	}

	const auto requestedFormat = gli::format(format);
	const bool pbm = requestedFormat == gli::FORMAT_R8_UNORM_PACK8;
	const bool pgm =
		requestedFormat == gli::FORMAT_R8_UNORM_PACK8 ||
		requestedFormat == gli::FORMAT_R16_UNORM_PACK16;
	const bool ppm =
		requestedFormat == gli::FORMAT_RGB8_UNORM_PACK8 ||
		requestedFormat == gli::FORMAT_RGB16_UNORM_PACK16;

	if (!pbm && !pgm && !ppm)
		throw std::runtime_error("unsupported format for anymap export");

	std::ofstream file(filename, std::ios::binary);
	if (!file)
		throw std::runtime_error("could not open anymap output file");

	const bool sixteenBit =
		requestedFormat == gli::FORMAT_R16_UNORM_PACK16 ||
		requestedFormat == gli::FORMAT_RGB16_UNORM_PACK16;

	const auto width = image->getWidth(0);
	const auto height = image->getHeight(0);
	const auto maxValue = sixteenBit ? 65535u : 255u;

	file << (pbm ? "P4\n" : pgm ? "P5\n" : "P6\n");
	file << width << ' ' << height << '\n';

	if (!pbm)
		file << maxValue << '\n';

	size_t size = 0;
	const auto data = image->getData(0, 0, size);

	auto getChannel = [&](uint32_t pixel, uint32_t channel) -> float
	{
		if (image->getFormat() == gli::FORMAT_RGBA32_SFLOAT_PACK32)
		{
			const auto values = reinterpret_cast<const float*>(data);
			return std::clamp(values[pixel * 4u + channel], 0.0f, 1.0f);
		}

		if (isFormat(
			image->getFormat(),
			gli::FORMAT_RGBA8_UNORM_PACK8,
			gli::FORMAT_RGBA8_SRGB_PACK8))
		{
			return data[pixel * 4u + channel] / 255.0f;
		}

		throw std::runtime_error("unsupported source format for anymap export");
	};

	for (uint32_t y = 0; y < height; ++y)
	{
		for (uint32_t x = 0; x < width; ++x)
		{
			const auto pixel = y * width + x;

			if (pbm)
			{
				static uint8_t packed = 0;
				if (x % 8u == 0u)
					packed = 0;

				if (getChannel(pixel, 0) < 0.5f)
					packed |= static_cast<uint8_t>(1u << (7u - (x % 8u)));

				if (x % 8u == 7u || x + 1u == width)
					file.put(static_cast<char>(packed));
			}
			else if (pgm)
			{
				const auto value = static_cast<uint32_t>(
					std::lround(getChannel(pixel, 0) * maxValue));

				if (sixteenBit)
				{
					file.put(static_cast<char>((value >> 8u) & 0xffu));
					file.put(static_cast<char>(value & 0xffu));
				}
				else
				{
					file.put(static_cast<char>(value));
				}
			}
			else
			{
				for (uint32_t channel = 0; channel < 3; ++channel)
				{
					const auto value = static_cast<uint32_t>(
						std::lround(getChannel(pixel, channel) * maxValue));

					if (sixteenBit)
					{
						file.put(static_cast<char>((value >> 8u) & 0xffu));
						file.put(static_cast<char>(value & 0xffu));
					}
					else
					{
						file.put(static_cast<char>(value));
					}
				}
			}
		}

		set_progress((y * 100) / height);
	}

	if (!file)
		throw std::runtime_error("failed while writing anymap file");
}
