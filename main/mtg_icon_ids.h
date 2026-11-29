#pragma once
#include <cstdint>
#include <string_view>
namespace mtg_icons {
enum class Icon : uint8_t { Poison, Rad, CommanderDeaths, Experience, Energy, Treasures, Storm, Tickets, Speed, Ring, Dungeon, Monarch, Initiative, CitysBlessing, DayNight, Emblems, ManaPool, Turn, Custom, BlueMana, RedMana, GreenMana, BlackMana, WhiteMana, CommanderCasts, Count };
constexpr Icon fromId(std::string_view id) {
    if (id == "poison") return Icon::Poison;
    if (id == "rad") return Icon::Rad;
    if (id == "commander_deaths") return Icon::CommanderDeaths;
    if (id == "commander_casts") return Icon::CommanderCasts;
    if (id == "experience") return Icon::Experience;
    if (id == "energy") return Icon::Energy;
    if (id == "treasures") return Icon::Treasures;
    if (id == "storm") return Icon::Storm;
    if (id == "tickets") return Icon::Tickets;
    if (id == "speed") return Icon::Speed;
    if (id == "ring") return Icon::Ring;
    if (id == "dungeon") return Icon::Dungeon;
    if (id == "monarch") return Icon::Monarch;
    if (id == "initiative") return Icon::Initiative;
    if (id == "citys_blessing") return Icon::CitysBlessing;
    if (id == "day_night") return Icon::DayNight;
    if (id == "emblems") return Icon::Emblems;
    if (id == "mana_pool") return Icon::ManaPool;
    if (id == "turn") return Icon::Turn;
    if (id == "mana_blue") return Icon::BlueMana;
    if (id == "mana_red") return Icon::RedMana;
    if (id == "mana_green") return Icon::GreenMana;
    if (id == "mana_black") return Icon::BlackMana;
    if (id == "mana_white") return Icon::WhiteMana;
    return Icon::Custom;
}
constexpr int kSize=24;
}
