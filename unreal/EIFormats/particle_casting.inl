// Adapted from DoctorGester/ei-rebuild c3ea939bd808cd942564204e93573300daed00b6
// assets/effects/{CastingFire,CastingElectricity}.effect.toml, as ordered JSON.
/*
MIT License

Copyright (c) 2026 DoctorGester

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
if (name == "castingfire") return R"effect({
  "texture": "FireSmoke",
  "attach": "attached_only",
  "part": "effect_point",
  "emit": {
    "rate": 20
  },
  "vars": {
    "picks": 26,
    "reach": 3,
    "spark_size": 0.08,
    "swell": 1.07,
    "inward": 0.07692308,
    "made": 0,
    "radius": 0,
    "cd": {
      "start": 6,
      "tick": "made && !(emitting && attached) && cd > 0 ? cd - 1 : cd"
    },
    "cap": {
      "start": 255,
      "tick": "made && !(emitting && attached) ? countdown_alpha[cd] : cap"
    }
  },
  "tables": {
    "countdown_alpha": [
      0,
      32,
      64,
      112,
      160,
      208,
      255
    ],
    "life_alpha": [
      0,
      255,
      255,
      255,
      255,
      255,
      255,
      255,
      224,
      192,
      128,
      64,
      32,
      16
    ]
  },
  "on": [
    {
      "event": "before_emit",
      "when": "made == 0",
      "do": [
        {
          "set": "radius",
          "value": "(carrier_unit ? carrier_unit_radius : carrier_radius * 0.8) * reach"
        },
        {
          "add_anchor": "swirl",
          "count": 5
        },
        {
          "set": "made",
          "value": 1
        }
      ]
    }
  ],
  "anchor": [
    {
      "name": "swirl",
      "count": 0,
      "vars": {
        "p": {
          "start": "ball() * 10",
          "tick": "a.p + a.v"
        },
        "v": {
          "start": "ball() * 0.1",
          "tick": "range(vec3(-0.1), vec3(0.1)) + a.v * 0.95 - a.p * 0.0005"
        }
      }
    }
  ],
  "particle": [
    {
      "name": "spark",
      "lifetime": 13,
      "spawn": "ball()",
      "position": {
        "tick": "origin + p.d * p.away"
      },
      "size": {
        "start": "(below(0.8) + 0.6) * spark_size * p.away",
        "tick": "p.size * swell"
      },
      "alpha": {
        "start": 0,
        "tick": "min(life_alpha[p.life], cap)"
      },
      "frame": {
        "start": 14,
        "tick": "p.frame - 1 + (p.life % 4 == 0 ? 1 : 0)"
      },
      "kill": "cap == 0",
      "vars": {
        "pk": "pick(picks)",
        "d": "normalize(p.pk == 0 ? p.spawn : p.spawn + ((p.pk - 1) % 5 == 0 ? vec3(radius, spark_size, 0) : swirl.p[(p.pk - 1) % 5 - 1]))",
        "away": {
          "start": "radius * 0.6",
          "tick": "p.away - radius * 0.6 * inward"
        }
      }
    }
  ]
})effect";
if (name == "castingelectricity") return R"effect({
  "like": "CastingFire",
  "texture": "Casting8",
  "vars": {
    "picks": 6
  },
  "particle": [
    {
      "name": "spark",
      "frame": {
        "tick": "p.frame - 1"
      }
    }
  ]
})effect";
