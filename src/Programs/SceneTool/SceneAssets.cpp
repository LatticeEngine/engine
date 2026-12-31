#include "SceneTool/SceneAssets.h"

#include <cstddef>
#include <set>
#include <system_error>
#include <variant>

#include "Asset/MaterialFile.h"
#include "Asset/SceneFile.h"
#include "IO/File.h"
#include "Logging/Logger.h"

namespace lattice::scenetool {
	namespace {
		std::filesystem::path toPath(const std::string& text)
		{
			return std::filesystem::path(std::u8string(text.begin(), text.end()));
		}

		class Search {
		public:
			explicit Search(const std::filesystem::path& assets) : _assets(assets) {}

			// Adds a file and what it uses. False if it cannot be read. Nothing happens if the folder does not have it.
			bool add(const std::string& name)
			{
				const std::filesystem::path path = toPath(name).lexically_normal();
				std::error_code ignored;
				if (path.empty() || path.has_root_path() || *path.begin() == ".." || !std::filesystem::is_regular_file(_assets / path, ignored))
					return true;
				const std::u8string text = path.generic_u8string();
				if (!found.insert(std::string(text.begin(), text.end())).second)
					return true;	// already read, or being read: two scenes can name each other
				if (path.extension() == ".lscene")
					return addScene(_assets / path);
				if (path.extension() == ".lmaterial")
					return addMaterial(_assets / path);
				return true;
			}

			std::set<std::string> found;

		private:
			bool addScene(const std::filesystem::path& file)
			{
				const std::optional<asset::SceneData> scene = asset::loadSceneFile(file);
				if (!scene)
					return false;	// logged
				for (const asset::NodeData& node : scene->nodes)
					for (const asset::ComponentData& component : node.components)
						for (const asset::FieldData& field : component.fields)
							if (const auto* const text = std::get_if<std::string>(&field.value); text != nullptr && !add(text->substr(0, text->find(':'))))
								return false;
				return true;
			}

			bool addMaterial(const std::filesystem::path& file)
			{
				const std::optional<asset::MaterialData> material = asset::loadMaterialFile(file);
				if (!material)
					return false;	// logged
				for (const asset::MaterialImage& image : material->images)
					if (!add(image.path))
						return false;
				return true;
			}

			const std::filesystem::path& _assets;
		};
	}

	std::optional<std::vector<std::string>> assetsOf(const std::filesystem::path& scene, const std::filesystem::path& assets)
	{
		Search search(assets);
		const std::u8string name = scene.generic_u8string();
		if (!search.add(std::string(name.begin(), name.end())))
			return std::nullopt;
		if (search.found.empty())
		{
			LATTICE_LOG_ERROR(Asset, "The scene {} is not in {}", io::toText(scene), io::toText(assets));
			return std::nullopt;
		}
		return std::vector<std::string>(search.found.begin(), search.found.end());
	}
}
