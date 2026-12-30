#include "Asset/MaterialFile.h"

#include "IO/ByteReader.h"
#include "IO/ByteWriter.h"
#include "IO/File.h"
#include "Logging/Logger.h"

namespace lattice::asset {
	namespace {
		// false if the byte is neither 0 nor 1.
		bool readFlag(io::ByteReader& in, bool& flag)
		{
			const std::uint8_t byte = in.readU8();
			flag = byte == 1;
			return byte <= 1;
		}

		std::string_view readMaterial(io::ByteReader& in, MaterialData& material)
		{
			material.surface = in.readName();
			const bool isTwoSidedRight = readFlag(in, material.twoSided);
			const bool isMaskedRight = readFlag(in, material.masked);
			material.alphaCutoff = in.readFloat();
			const std::uint32_t valueCount = in.readU32();

			if (in.isPastEnd())
				return "ends in the middle";
			if (material.surface.empty())
				return "has no surface";
			if (!isMaskedRight || !isTwoSidedRight)
				return "has a bool that is neither 0 nor 1";

			for (std::uint32_t i = 0; i < valueCount; ++i)
			{
				const std::optional<FieldData> value = readField(in);
				if (in.isPastEnd())
					return "ends in the middle";
				if (value)	// else, a type that we do not know
					material.values.push_back(*value);
			}

			const std::uint32_t imageCount = in.readU32();
			for (std::uint32_t i = 0; i < imageCount; ++i)
			{
				MaterialImage image;

				image.name = in.readName();
				image.path = in.readName();

				const bool isColorRight = readFlag(in, image.isColor);
				if (in.isPastEnd())
					return "ends in the middle";
				if (!isColorRight)
					return "has a bool that is neither 0 nor 1";

				material.images.push_back(image);
			}
			return in.isPastEnd() ? "ends in the middle" : "";
		}
	}

	std::vector<std::byte> encodeMaterialFile(const MaterialData& material)
	{
		io::ByteWriter out;
		for (const char letter : kMaterialFileMagic)
			out.writeU8(static_cast<std::uint8_t>(letter));

		out.writeU32(kMaterialFileVersion);
		out.writeName(material.surface);
		out.writeU8(material.twoSided);
		out.writeU8(material.masked);
		out.writeFloat(material.alphaCutoff);

		out.writeU32(static_cast<std::uint32_t>(material.values.size()));
		for (const FieldData& value : material.values)
			writeField(out, value);

		out.writeU32(static_cast<std::uint32_t>(material.images.size()));
		for (const MaterialImage& image : material.images)
		{
			out.writeName(image.name);
			out.writeName(image.path);
			out.writeU8(image.isColor);
		}
		return out.take();
	}

	std::optional<MaterialData> decodeMaterialFile(std::span<const std::byte> bytes, std::string_view sourceName)
	{
		io::ByteReader in(bytes);
		for (const char letter : kMaterialFileMagic)
		{
			if (in.readU8() != static_cast<std::uint8_t>(letter))
			{
				LATTICE_LOG_ERROR(Asset, "{} is not a material file: its magic is not LTMA", sourceName);
				return std::nullopt;
			}
		}

		const std::uint32_t version = in.readU32();
		if (!in.isPastEnd() && version != kMaterialFileVersion)
		{
			LATTICE_LOG_ERROR(Asset, "Material file {} has version {}, the engine reads version {}", sourceName, version, kMaterialFileVersion);
			return std::nullopt;
		}

		MaterialData material;
		const std::string_view problem = readMaterial(in, material);
		if (!problem.empty())
		{
			LATTICE_LOG_ERROR(Asset, "Material file {} {}", sourceName, problem);
			return std::nullopt;
		}

		if (in.remaining() > 0)
		{
			LATTICE_LOG_ERROR(Asset, "Material file {} has {} bytes after its end", sourceName, in.remaining());
			return std::nullopt;
		}
		return material;
	}

	bool saveMaterialFile(const std::filesystem::path& path, const MaterialData& material)
	{
		if (io::replaceFile(path, encodeMaterialFile(material)))
			return true;
		LATTICE_LOG_ERROR(Asset, "Could not write the material {}", io::toText(path));
		return false;
	}

	std::optional<MaterialData> loadMaterialFile(const std::filesystem::path& path)
	{
		const std::optional<std::vector<std::byte>> bytes = io::readFile(path);
		if (!bytes)
		{
			LATTICE_LOG_ERROR(Asset, "Could not read the material {}", io::toText(path));
			return std::nullopt;
		}
		return decodeMaterialFile(*bytes, io::toText(path));	// it says what is wrong
	}
}
