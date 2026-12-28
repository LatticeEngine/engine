#include "Renderer/ShadowChanges.h"

namespace lattice::renderer {
	void ShadowChanges::begin()
	{
		++_frame;
		_changes.clear();
	}

	void ShadowChanges::add(const void* object, MeshHandle mesh, const ShadowObjectConstants& caster, MaterialHandle mask, std::uint64_t maskVersion)
	{
		const auto [entry, isNew] = _known.try_emplace(object);
		Known& known = entry->second;
		known.frame = _frame;
		// Exact: under a tolerance, an object that moves slowly would leave its shadow behind.
		if (!isNew && known.mesh == mesh && known.world == caster.world && known.mask == mask && known.maskVersion == maskVersion)
			return;
		if (!isNew)
			_changes.push_back(known.box);
		known.mesh = mesh;
		known.world = caster.world;
		known.mask = mask;
		known.maskVersion = maskVersion;
		known.box = { caster.boxMin, caster.radius, caster.boxMax };
		_changes.push_back(known.box);
	}

	std::span<const ShadowChange> ShadowChanges::end()
	{
		std::erase_if(_known, [this](const auto& entry) {
			if (entry.second.frame == _frame)
				return false;
			_changes.push_back(entry.second.box);
			return true;
		});
		return _changes;
	}
}
