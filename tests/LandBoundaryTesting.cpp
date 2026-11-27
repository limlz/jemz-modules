#include "LandBoundary.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

// Headless tests for Singapore's land outline (SCRUM-206). Run one case by name:
// sggw_land_boundary_tests <case>. Each case returns the number of failed checks, so 0 means pass.
namespace {

int check(bool Condition, const char* Message) {
	if (!Condition) {
		std::cerr << "FAIL: " << Message << std::endl;
		return 1;
	}
	return 0;
}

// The same box as data/validation.json.
data::BoundingBox singapore_box() {
	data::BoundingBox Box;
	Box.MinLatitude = 1.13;
	Box.MaxLatitude = 1.48;
	Box.MinLongitude = 103.59;
	Box.MaxLongitude = 104.10;
	return Box;
}

// The real outline loads with every land area, its holes and the coast margin.
int real_outline_loads() {
	const auto Land = data::load_land_boundary();
	std::size_t Holes = 0;
	for (const auto& Polygon : Land.m_Polygons) Holes += Polygon.Holes.size();
	int Fails = 0;
	Fails += check(Land.m_Polygons.size() == 46, "46 land areas (mainland and islands)");
	Fails += check(Holes == 4, "4 holes of inland water");
	Fails += check(Land.m_CoastMarginMeters == 150.0, "a 150 m coast margin");
	return Fails;
}

// Real places on land pass; Johor, Batam and open water fail, even inside the box.
int known_places() {
	const auto Land = data::load_land_boundary();
	const auto Box = singapore_box();
	struct Place { const char* m_Name; double m_Latitude; double m_Longitude; bool m_OnLand; };
	const Place Places[] = {
		{"Marina Bay Sands", 1.2834, 103.8607, true},
		{"Sentosa", 1.2494, 103.8303, true},
		{"Jurong Island", 1.2660, 103.6990, true},
		{"Pulau Ubin", 1.4044, 103.9625, true},
		{"Changi Airport", 1.3644, 103.9915, true},
		{"Woodlands Checkpoint", 1.4450, 103.7690, true},
		{"East Coast Park beach", 1.3005, 103.9150, true},
		{"Johor Bahru city", 1.4655, 103.7578, false},
		{"Batam (Nongsa)", 1.1970, 104.0950, false},
		{"Singapore Strait", 1.2200, 103.9000, false},
		{"Johor Strait", 1.4600, 103.7300, false},
	};
	int Fails = 0;
	for (const Place& Item : Places) {
		const bool OnLand = data::is_in_singapore({Item.m_Latitude, Item.m_Longitude}, Box, Land);
		if (OnLand != Item.m_OnLand) {
			std::cerr << "  " << Item.m_Name << (Item.m_OnLand ? " should be on land" : " should not be on land") << std::endl;
			Fails += check(false, "a known place is on the wrong side of the outline");
		}
	}
	return Fails;
}

// Just off the coast is still Singapore; further out is not. A margin of 0 means land only.
int coast_margin() {
	data::LandBoundary Land;
	Land.m_Polygons.push_back({{{1.30, 103.80}, {1.30, 103.81}, {1.31, 103.81}, {1.31, 103.80}, {1.30, 103.80}}, {}});
	Land.m_CoastMarginMeters = 150.0;
	const auto Box = singapore_box();
	const double PerLat = data::meters_per_degree_latitude();
	const data::GeoPoint Near{1.31 + 100.0 / PerLat, 103.805};
	const data::GeoPoint Far{1.31 + 300.0 / PerLat, 103.805};
	int Fails = 0;
	Fails += check(data::is_in_singapore(Near, Box, Land), "100 m off the coast is within the margin");
	Fails += check(!data::is_in_singapore(Far, Box, Land), "300 m off the coast is not");
	Land.m_CoastMarginMeters = 0.0;
	Fails += check(!data::is_in_singapore(Near, Box, Land), "with no margin, only land counts");
	return Fails;
}

// The box is checked first, and NaN points and an empty outline are never Singapore.
int box_nan_and_empty() {
	const auto Land = data::load_land_boundary();
	const double Nan = std::numeric_limits<double>::quiet_NaN();
	auto SmallBox = singapore_box();
	SmallBox.MaxLatitude = 1.30;   // Woodlands is on land, but north of this box
	int Fails = 0;
	Fails += check(!data::is_in_singapore({1.4450, 103.7690}, SmallBox, Land), "outside the box fails before the outline");
	Fails += check(!data::is_in_singapore({Nan, 103.86}, singapore_box(), Land), "a NaN point is not in Singapore");
	Fails += check(!data::is_in_singapore({1.2834, 103.8607}, singapore_box(), data::LandBoundary{}), "an empty outline has no land");
	return Fails;
}

// Writes Text to a temporary file and returns the error message from loading it ("" if none).
std::string load_error(const std::string& Text) {
	const auto Path = std::filesystem::temp_directory_path() / "sggw_land_boundary_test.json";
	{
		std::ofstream File(Path);
		File << Text;
	}
	std::string Message;
	try {
		data::load_land_boundary(Path.string());
	} catch (const std::runtime_error& Error) {
		Message = Error.what();
	}
	std::filesystem::remove(Path);
	return Message;
}

bool mentions(const std::string& Message, const char* Part) {
	return Message.find(Part) != std::string::npos;
}

// Bad files are rejected with a message naming the problem field.
int bad_files_are_rejected() {
	const std::string Ring = "[[103.80,1.30],[103.81,1.30],[103.81,1.31],[103.80,1.31],[103.80,1.30]]";
	int Fails = 0;
	Fails += check(load_error("{\"boundary\":{\"coast_margin_m\":150,\"polygons\":[{\"outer\":" + Ring + "}]}}").empty(),
		"a valid file loads");
	Fails += check(mentions(load_error("{ not json"), "invalid JSON"), "broken JSON is rejected");
	Fails += check(mentions(load_error("{\"boundary\":{\"coast_margin_m\":150,\"polygons\":[]}}"), "boundary.polygons"),
		"no polygons is rejected");
	Fails += check(mentions(load_error("{\"boundary\":{\"coast_margin_m\":-5,\"polygons\":[{\"outer\":" + Ring + "}]}}"),
		"coast_margin_m"), "a negative margin is rejected");
	Fails += check(mentions(load_error("{\"boundary\":{\"coast_margin_m\":150,\"polygons\":[{\"outer\":[[103.8,1.3],[103.81,1.3],[103.8,1.3]]}]}}"),
		"polygons[0].outer"), "a ring of 3 points is rejected");
	Fails += check(mentions(load_error("{\"boundary\":{\"coast_margin_m\":150,\"polygons\":[{\"outer\":[[103.80,1.30],[103.81,1.30],[103.81,1.31],[103.80,1.31]]}]}}"),
		"must end on its first point"), "an unclosed ring is rejected");
	Fails += check(mentions(load_error("{\"boundary\":{\"coast_margin_m\":150,\"polygons\":[{\"outer\":[[103.80,1.30],[103.81],[103.81,1.31],[103.80,1.31],[103.80,1.30]]}]}}"),
		"outer[1]"), "a point without a latitude is rejected");
	bool Threw = false;
	try {
		data::load_land_boundary("no/such/file.json");
	} catch (const std::runtime_error&) {
		Threw = true;
	}
	Fails += check(Threw, "a missing file is rejected");
	return Fails;
}

}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::cerr << "usage: sggw_land_boundary_tests <case>" << std::endl;
		return 2;
	}
	struct Case { const char* m_Name; int (*m_Run)(); };
	const Case Cases[] = {
		{"real_outline_loads", real_outline_loads},
		{"known_places", known_places},
		{"coast_margin", coast_margin},
		{"box_nan_and_empty", box_nan_and_empty},
		{"bad_files_are_rejected", bad_files_are_rejected},
	};
	for (const Case& Test : Cases) {
		if (std::strcmp(argv[1], Test.m_Name) == 0) return Test.m_Run();
	}
	std::cerr << "unknown case: " << argv[1] << std::endl;
	return 2;
}
