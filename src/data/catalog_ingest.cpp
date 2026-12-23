#include <cstdlib>
#include <exception>
#include <optional>
#include <string>
#include <vector>

#include "omc/casc/storage.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/catalog.hpp"

namespace omc::data {

void Catalog::ingest_named(const casc::Storage& store, const std::vector<std::string>& names) {
    if (std::getenv("OMC_CATALOG_SERIAL_OLD")) {
        for (const std::string& name : names) try {
                ingest(store.read_by_name(name));
            } catch (const std::exception&) {
                load_skips_.push_back(name);
            }
        return;
    }
    std::vector<std::optional<core::XmlNode>> roots(names.size());
    std::vector<std::exception_ptr> errors(names.size());
    core::RowPool::instance().run(0, int(names.size()), 1, [&](int a, int b) {
        for (std::size_t i = std::size_t(a); i < std::size_t(b); ++i) try {
                const std::vector<std::uint8_t> xml = store.read_by_name(names[i]);
                if (!xml.empty()) roots[i] = core::xml_parse(xml);
            } catch (...) {
                errors[i] = std::current_exception();
            }
    });
    for (std::size_t i = 0; i < names.size(); ++i) try {
            if (errors[i]) std::rethrow_exception(errors[i]);
            if (roots[i]) merge(std::move(*roots[i]));
            roots[i].reset();
        } catch (const std::exception&) {
            load_skips_.push_back(names[i]);
        }
}

}
