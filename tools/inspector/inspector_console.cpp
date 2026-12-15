// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
//
// Optional human inspector frontend. It is a thin client over the same JSONL
// diagnostics protocol used by the AI CLI; it owns no framework state and can
// be removed without losing any debug capability (the CLI/pipe remain
// authoritative). Views are human-readable renderings of protocol responses.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "inspector_client.h"

namespace {

void PrettyJson(std::string_view json, std::string* out) {
  out->clear();
  int indent = 0;
  bool in_string = false;
  bool escaped = false;
  auto newline = [&]() {
    out->push_back('\n');
    out->append(static_cast<size_t>(indent) * 2u, ' ');
  };
  for (char character : json) {
    if (in_string) {
      out->push_back(character);
      if (escaped) {
        escaped = false;
      } else if (character == '\\') {
        escaped = true;
      } else if (character == '"') {
        in_string = false;
      }
      continue;
    }
    switch (character) {
      case '"':
        in_string = true;
        out->push_back(character);
        break;
      case '{':
      case '[':
        out->push_back(character);
        ++indent;
        newline();
        break;
      case '}':
      case ']':
        --indent;
        newline();
        out->push_back(character);
        break;
      case ',':
        out->push_back(character);
        newline();
        break;
      case ':':
        out->append(": ");
        break;
      case ' ':
      case '\n':
      case '\r':
      case '\t':
        break;
      default:
        out->push_back(character);
        break;
    }
  }
}

std::string ExtractResult(const std::string& response) {
  const size_t key = response.find("\"result\":");
  if (key == std::string::npos) {
    return response;
  }
  size_t begin = response.find_first_not_of(" \t", key + 9);
  if (begin == std::string::npos) {
    return response;
  }
  if (response[begin] != '{' && response[begin] != '[' && response[begin] != '"') {
    // Scalar/null/boolean result.
    const size_t end = response.find_first_of(",}", begin);
    return response.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
  }
  const char open = response[begin];
  const char close = open == '{' ? '}' : (open == '[' ? ']' : '"');
  int depth = 0;
  bool in_string = false;
  bool escaped = false;
  for (size_t index = begin; index < response.size(); ++index) {
    const char character = response[index];
    if (in_string) {
      if (escaped) {
        escaped = false;
      } else if (character == '\\') {
        escaped = true;
      } else if (character == '"') {
        in_string = false;
      }
      continue;
    }
    if (character == '"') {
      in_string = true;
      continue;
    }
    if (character == open) {
      ++depth;
    } else if (character == close) {
      --depth;
      if (depth == 0) {
        return response.substr(begin, index - begin + 1);
      }
    }
  }
  return response;
}

std::vector<std::string> Tokens(const std::string& text) {
  std::istringstream stream(text);
  std::vector<std::string> tokens;
  std::string token;
  while (stream >> token) {
    tokens.push_back(token);
  }
  return tokens;
}

class Console {
 public:
  bool Connect(const std::string& pipe) {
    if (!client_.Connect(pipe, 5000)) {
      std::fprintf(stderr, "inspector: connect failed: %s\n", pipe.c_str());
      return false;
    }
    connected_ = true;
    return true;
  }

  bool Send(const std::string& command, std::string* result) {
    std::string response;
    if (!client_.Request(command, &response, 5000)) {
      std::fprintf(stderr, "inspector: request timed out\n");
      return false;
    }
    if (response.find("\"schema\":\"wenyi.debug.response\"") == std::string::npos) {
      std::fprintf(stderr, "inspector: non-protocol response: %s\n", response.c_str());
      return false;
    }
    if (response.find("\"ok\":true") == std::string::npos) {
      std::fprintf(stderr, "inspector: command failed: %s\n", response.c_str());
      return false;
    }
    *result = ExtractResult(response);
    return true;
  }

  void View(const std::string& kind, const std::string& category) {
    std::string result;
    if (!Send("{\"command\":\"snapshot\",\"kind\":\"" + kind + "\",\"category\":\"" + category +
                  "\"}",
              &result)) {
      return;
    }
    std::string pretty;
    PrettyJson(result, &pretty);
    std::printf("== %s.%s ==\n%s\n", kind.c_str(), category.c_str(), pretty.c_str());
  }

  void State() {
    std::string result;
    if (!Send("{\"command\":\"debug.state\"}", &result)) {
      return;
    }
    std::string pretty;
    PrettyJson(result, &pretty);
    std::printf("== debug.state ==\n%s\n", pretty.c_str());
  }

  void Control(const std::string& command, const std::string& kind = {}) {
    std::string json = "{\"command\":\"" + command + "\"";
    if (!kind.empty()) {
      json += ",\"kind\":\"" + kind + "\"";
    }
    json += "}";
    std::string result;
    if (Send(json, &result)) {
      std::printf("%s ok\n", command.c_str());
    }
  }

  void PathCommand(const std::string& command, const std::string& path) {
    std::string normalized = path;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    std::string result;
    if (!Send("{\"command\":\"" + command + "\",\"path\":\"" + normalized + "\"}", &result)) {
      return;
    }
    std::string pretty;
    PrettyJson(result, &pretty);
    std::printf("%s\n", pretty.c_str());
  }

  bool RunScript(const std::string& path) {
    std::ifstream file(path);
    if (!file.good()) {
      return false;
    }
    std::string line;
    while (std::getline(file, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      if (!Handle(line)) {
        return line.rfind("quit", 0) == 0;
      }
    }
    return true;
  }

  bool Handle(const std::string& line) {
    std::string command = line;
    std::string argument;
    const size_t space = line.find(' ');
    if (space != std::string::npos) {
      command = line.substr(0, space);
      argument = line.substr(space + 1);
      while (!argument.empty() && argument.front() == ' ') argument.erase(argument.begin());
    }
    if (command == "quit") {
      return false;
    }
    if (command == "help") {
      std::printf(
          "views: tree style layout display focus hover scroll input a11y window dpi present\n"
          "       performance memory threads errors automation stores selectors bindings\n"
          "       components pages router windows messages tasks\n"
          "commands: view <category> | core <name> | runtime <name> | state | pause | resume\n"
          "          step frame|event|message|task|task_completion | capture <path>\n"
          "          bp add <domain> <target> [key] | bp clear | bp list\n"
          "          watch add <label> <source> <id> <key> <value> | watch clear | watch list\n"
          "          bundle <path> | stack | errors | error.context | raw <json> | quit\n");
      return true;
    }
    if (command == "view" || command == "core") {
      View("core", argument.empty() ? "scene" : argument);
      return true;
    }
    if (command == "runtime") {
      View("runtime", argument.empty() ? "stores" : argument);
      return true;
    }
    if (command == "tree") {
      View("core", "scene");
      return true;
    }
    if (command == "state") {
      State();
      return true;
    }
    if (command == "pause") {
      Control("debug.pause");
      return true;
    }
    if (command == "resume") {
      Control("debug.resume");
      return true;
    }
    if (command == "step") {
      Control("debug.step", argument.empty() ? "frame" : argument);
      return true;
    }
    if (command == "bp") {
      const std::vector<std::string> tokens = Tokens(argument);
      if (tokens.empty() || tokens[0] == "list") {
        std::string result;
        if (Send("{\"command\":\"debug.breakpoint.list\"}", &result)) {
          std::string pretty;
          PrettyJson(result, &pretty);
          std::printf("%s\n", pretty.c_str());
        }
      } else if (tokens[0] == "clear") {
        std::string result;
        if (Send("{\"command\":\"debug.breakpoint.clear\"}", &result)) {
          std::printf("breakpoints cleared\n");
        }
      } else if (tokens[0] == "add" && tokens.size() >= 3) {
        std::string json = "{\"command\":\"debug.breakpoint.add\",\"domain\":\"" +
                           tokens[1] + "\",\"target\":" + tokens[2];
        if (tokens.size() >= 4) {
          json += ",\"key\":" + tokens[3];
        }
        json += "}";
        std::string result;
        if (Send(json, &result)) {
          std::printf("breakpoint added\n");
        }
      } else {
        std::printf("usage: bp add <domain> <target> [key] | bp clear | bp list\n");
      }
      return true;
    }
    if (command == "watch") {
      const std::vector<std::string> tokens = Tokens(argument);
      if (tokens.empty() || tokens[0] == "list") {
        std::string result;
        if (Send("{\"command\":\"debug.watch.list\"}", &result)) {
          std::string pretty;
          PrettyJson(result, &pretty);
          std::printf("%s\n", pretty.c_str());
        }
      } else if (tokens[0] == "clear") {
        std::string result;
        if (Send("{\"command\":\"debug.watch.clear\"}", &result)) {
          std::printf("watches cleared\n");
        }
      } else if (tokens[0] == "add" && tokens.size() >= 6) {
        const bool numeric = std::all_of(tokens[5].begin(), tokens[5].end(), [](char c) {
          return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
        });
        std::string json =
            "{\"command\":\"debug.watch.add\",\"label\":\"" + tokens[1] +
            "\",\"condition\":{\"source\":\"" + tokens[2] + "\",\"id\":" + tokens[3] +
            ",\"key\":" + tokens[4] + ",\"op\":\"eq\",\"value\":";
        json += numeric ? tokens[5] : ("\"" + tokens[5] + "\"");
        json += "}}";
        std::string result;
        if (Send(json, &result)) {
          std::printf("watch added\n");
        }
      } else {
        std::printf(
            "usage: watch add <label> <source> <id> <key> <value> | watch clear | watch list\n");
      }
      return true;
    }
    if (command == "capture") {
      PathCommand("capture", argument);
      return true;
    }
    if (command == "bundle") {
      PathCommand("bundle.write", argument);
      return true;
    }
    if (command == "stack") {
      std::string result;
      if (Send("{\"command\":\"stack\",\"max_frames\":32}", &result)) {
        std::string pretty;
        PrettyJson(result, &pretty);
        std::printf("%s\n", pretty.c_str());
      }
      return true;
    }
    if (command == "errors") {
      View("core", "errors");
      return true;
    }
    if (command == "error.context") {
      std::string result;
      if (Send("{\"command\":\"error.context\"}", &result)) {
        std::string pretty;
        PrettyJson(result, &pretty);
        std::printf("%s\n", pretty.c_str());
      }
      return true;
    }
    if (command == "raw") {
      std::string result;
      if (Send(argument, &result)) {
        std::string pretty;
        PrettyJson(result, &pretty);
        std::printf("%s\n", pretty.c_str());
      }
      return true;
    }
    std::printf("unknown command: %s (try help)\n", command.c_str());
    return true;
  }

 private:
  wenyi::inspector::PipeClient client_;
  bool connected_ = false;
};

}  // namespace

int main(int argc, char** argv) {
  std::string pipe;
  std::string script;
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--pipe" && index + 1 < argc) {
      pipe = argv[++index];
    } else if (argument == "--script" && index + 1 < argc) {
      script = argv[++index];
    } else if (argument == "--help" || argument == "-h") {
      std::printf("usage: wenyi_inspector_console --pipe NAME [--script FILE]\n");
      return 0;
    }
  }
  if (pipe.empty()) {
    std::fprintf(stderr, "inspector: --pipe is required\n");
    return 2;
  }
  Console console;
  if (!console.Connect(pipe)) {
    return 4;
  }
  if (!script.empty()) {
    return console.RunScript(script) ? 0 : 3;
  }
  std::printf("wenyi human inspector (console). type help, quit to exit.\n");
  std::string line;
  while (std::getline(std::cin, line)) {
    if (!console.Handle(line)) {
      break;
    }
  }
  return 0;
}
