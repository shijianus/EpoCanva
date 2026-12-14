#include "backend.h"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>

#define CHECK(test) do { if (!(test)) { std::cerr << "failed line " << __LINE__ << '\n'; return 1; } } while (0)

std::string Read(const std::string& file) {
  std::ifstream stream(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
std::string Text(const ea_text& text) { return {text.text_utf8, text.size_utf8_bytes}; }

int main(int argc, char** argv) {
  CHECK(argc == 2);
  const auto model = Read(std::string(argv[1]) + "/model.tsv");
  auto expansions = Read(std::string(argv[1]) + "/abbreviations.tsv");
  CHECK(!model.empty() && !expansions.empty());
  uint64_t r = 0, s = 0, g = 0;
  CHECK(ea_create(nullptr, 0, nullptr, 0, &r) == EA_RESOURCE && !r);
  expansions[0] ^= 1;
  CHECK(ea_create(model.data(), model.size(), expansions.data(), expansions.size(), &r) == EA_RESOURCE);
  expansions[0] ^= 1;
  CHECK(ea_create(model.data(), model.size(), expansions.data(), expansions.size(), &r) == EA_OK && r);
  CHECK(ea_open(r, 0, &s, &g) == EA_DENIED && !s && !g);
  CHECK(ea_open(r, 1, &s, &g) == EA_OK && s && g);
  CHECK(ea_release(r) == EA_BUSY);
  ea_menu menu{};
  CHECK(ea_input(s, g, "\xc0\x80", 2, &menu) == EA_INVALID);
  CHECK(ea_input(s, g, "\xed\xa0\x80", 3, &menu) == EA_INVALID);
  CHECK(ea_input(s, g, nullptr, 0, &menu) == EA_INVALID);
  CHECK(ea_input(s, g, "a", 1, nullptr) == EA_INVALID);
  CHECK(ea_input(s, g + 1, "a", 1, &menu) == EA_STALE);
  int foreign = 0;
  std::thread wrong([&] { foreign = ea_close(s); });
  wrong.join();
  CHECK(foreign == EA_WRONG_THREAD);
  CHECK(ea_input(s, g, "hel", 3, &menu) == EA_OK && menu.row_count > 1);
  CHECK(menu.generation == g && Text(menu.preedit) == "hel");
  const auto version = menu.version, candidate = menu.rows[1].id;
  CHECK(ea_input(s, g, "brb", 3, &menu) == EA_OK);
  ea_text commit{};
  CHECK(ea_select(s, g, version, candidate, &commit) == EA_STALE && !commit.id);
  CHECK(ea_select(s, g, menu.version, candidate, &commit) == EA_STALE);
  CHECK(menu.row_count > 1 && Text(menu.rows[1]) == "be right back");
  CHECK(ea_select(s, g, menu.version, menu.rows[1].id, &commit) == EA_OK);
  CHECK(Text(commit) == Text(menu.rows[1]));
  CHECK(ea_input(s, g, "a", 1, &menu) == EA_BUSY);
  CHECK(ea_ack(s, g, commit.id, 1) == EA_OK);
  CHECK(ea_ack(s, g, commit.id, 1) == EA_STALE);
  CHECK(ea_input(s, g, "", 0, &menu) == EA_OK && menu.row_count > 0);
  CHECK(ea_close(s) == EA_OK && ea_close(s) == EA_CLOSED);
  CHECK(ea_input(s, g, "a", 1, &menu) == EA_CLOSED);
  CHECK(ea_release(r) == EA_OK && ea_release(r) == EA_CLOSED);
  CHECK(ea_open(r, 1, &s, &g) == EA_CLOSED);
  std::cout << "PASS resources, strict UTF-8, access, affinity, versions, prediction, commit, release\n";
}
