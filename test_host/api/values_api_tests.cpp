// SPDX-License-Identifier: GPL-3.0-or-later
#define private public
#define protected public
#include <catch2/catch_test_macros.hpp>
#include <ebus/detail/json_writer.hpp>
#include <string>

#include "api/values_api.hpp"
#include "app/command.hpp"
#include "app/command_manager.hpp"
#include "app/ebus_test_helpers.hpp"
#include "config/app_config.hpp"
#undef private
#undef protected

AppConfig& hostMutableConfig();

namespace {

std::string makeCommandJson() {
  return R"({
    "key":"01",
    "name":"Outside_Temperature",
    "read_cmd":"fe070009",
    "write_cmd":"50b509040e3300",
    "interval":60,
    "master":false,
    "fields":[
      {"name":"value","profile":"data2b_celsius","position":1,"ha_profile":"sensor_temperature"}
    ]
  })";
}

void insertTestCommand() {
  command_manager.wipeCommands();
  const std::string command_json = makeCommandJson();
  ebus::detail::JsonReader reader(command_json);
  Command command = Command::fromJson(reader);
  command_manager.insertCommand(std::move(command));
}

}  // namespace

TEST_CASE("ValuesApi write pending is resolved by a dedicated readback",
          "[values_api]") {
  REQUIRE(configureHostEbusController());
  command_manager.wipeCommands();
  hostMutableConfig().bus.write_enabled = true;

  const std::string json = R"({
    "key":"01",
    "name":"TestWrite",
    "read_cmd":"fe070009",
    "write_cmd":"50b509040e3300",
    "interval":60,
    "master":false,
    "fields":[
      {"name":"value","profile":"uint8_celsius","position":1}
    ]
  })";
  ebus::detail::JsonReader reader(json);
  REQUIRE(command_manager.insertCommand(Command::fromJson(reader)));
  Command* cmd = command_manager.findCommand("01");
  REQUIRE(cmd != nullptr);

  ebus::Sequence initial;
  initial.push_back(0x2a);
  cmd->setData(ebus::ByteView(initial));

  ValuesApi api(command_manager);
  httpd_req_t write_req{};
  write_req.body = R"({"key":"01","value":18})";
  write_req.content_len = static_cast<int>(write_req.body.size());
  REQUIRE(ValuesApi::handleValuesWrite(&write_req) == ESP_OK);
  REQUIRE(write_req.status == "200 OK");
  REQUIRE(cmd->isPending());

  const uint32_t write_session = cmd->getWriteSessionId();
  REQUIRE(write_session > 0);

  std::string pending_value;
  ebus::detail::JsonWriter pending_writer(
      [&pending_value](std::string_view s) { pending_value += s; });
  cmd->getValueJson(pending_writer);
  pending_writer.flush();
  REQUIRE(pending_value == "null");

  ebus::ProtocolInfo write_done{};
  write_done.session_id = write_session;
  write_done.message_type = ebus::MessageType::active;
  command_manager.updateData(write_done);
  REQUIRE(cmd->getWriteSessionId() == 0);

  const uint32_t read_session = cmd->getReadSessionId();
  REQUIRE(read_session > 0);
  REQUIRE(cmd->isPending());

  uint8_t master[] = {0x10, 0xfe, 0x07, 0x00, 0x09};
  uint8_t slave[] = {0x01, 0x2a};
  ebus::ProtocolInfo read_done{};
  read_done.session_id = read_session;
  read_done.message_type = ebus::MessageType::active;
  read_done.master_view = ebus::ByteView(master, sizeof(master));
  read_done.slave_view = ebus::ByteView(slave, sizeof(slave));
  command_manager.updateData(read_done);

  REQUIRE_FALSE(cmd->isPending());
  REQUIRE(cmd->getReadSessionId() == 0);
  REQUIRE(cmd->getData().size() == 1);
  REQUIRE(cmd->getData()[0] == 0x2a);

  httpd_req_t manual_read_req{};
  manual_read_req.body = R"({"key":"01"})";
  manual_read_req.content_len =
      static_cast<int>(manual_read_req.body.size());
  REQUIRE(ValuesApi::handleValuesRead(&manual_read_req) == ESP_OK);
  REQUIRE(manual_read_req.status == "200 OK");
  REQUIRE(cmd->isPending());
  const uint32_t manual_read_session = cmd->getReadSessionId();
  REQUIRE(manual_read_session > 0);

  ebus::ProtocolInfo read_error{};
  read_error.session_id = manual_read_session;
  read_error.is_error = true;
  read_error.terminal = false;  // scheduler will retry with backoff
  command_manager.updateData(read_error);
  REQUIRE(cmd->getReadSessionId() == manual_read_session);
  REQUIRE(cmd->isPending());

  // The successful retry resolves the same session and publishes its value.
  uint8_t retry_slave[] = {0x01, 0x2b};
  ebus::ProtocolInfo read_retry{};
  read_retry.session_id = manual_read_session;
  read_retry.message_type = ebus::MessageType::active;
  read_retry.master_view = ebus::ByteView(master, sizeof(master));
  read_retry.slave_view = ebus::ByteView(retry_slave, sizeof(retry_slave));
  command_manager.updateData(read_retry);
  REQUIRE_FALSE(cmd->isPending());
  REQUIRE(cmd->getReadSessionId() == 0);
  REQUIRE(cmd->getData().size() == 1);
  REQUIRE(cmd->getData()[0] == 0x2b);

  getEbusController().cancel(write_session);
  getEbusController().cancel(read_session);
  getEbusController().cancel(manual_read_session);
  command_manager.wipeCommands();
}

TEST_CASE("ValuesApi serves the values page", "[values_api]") {
  command_manager.wipeCommands();
  ValuesApi api(command_manager);
  httpd_req_t req{};

  REQUIRE(ValuesApi::handleValuesPage(&req) == ESP_OK);
  REQUIRE(req.status == "200 OK");
  REQUIRE(req.content_type == "text/html");
  REQUIRE(req.final_body == "<html><body>values</body></html>");
}

TEST_CASE("ValuesApi reads and writes by key", "[values_api]") {
  insertTestCommand();
  REQUIRE(command_manager.findCommand("01") != nullptr);
  hostMutableConfig().bus.write_enabled = true;

  ValuesApi api(command_manager);

  httpd_req_t read_req{};
  read_req.body = R"({"key":"01"})";
  read_req.content_len = static_cast<int>(read_req.body.size());
  REQUIRE(ValuesApi::handleValuesRead(&read_req) == ESP_OK);
  REQUIRE(read_req.status == "200 OK");
  REQUIRE(read_req.content_type == "application/json;charset=utf-8");
  REQUIRE(read_req.final_body.find(R"("id":"read")") != std::string::npos);
  REQUIRE(read_req.final_body.find(R"("status":"requested")") !=
          std::string::npos);

  httpd_req_t write_req{};
  write_req.body = R"({"key":"01","value":12.5})";
  write_req.content_len = static_cast<int>(write_req.body.size());
  REQUIRE(ValuesApi::handleValuesWrite(&write_req) == ESP_OK);
  REQUIRE(write_req.status == "200 OK");
  REQUIRE(write_req.final_body.find(R"("id":"write")") != std::string::npos);
  REQUIRE(write_req.final_body.find(R"("status":"successful")") !=
          std::string::npos);

  httpd_req_t list_req{};
  REQUIRE(ValuesApi::handleValues(&list_req) == ESP_OK);
  REQUIRE(list_req.content_type == "application/json;charset=utf-8");
  std::string values_body;
  for (const auto& chunk : list_req.chunks) values_body += chunk;
  REQUIRE(values_body.find(R"("key":"01")") != std::string::npos);
  REQUIRE(values_body.find(R"("name":"Outside_Temperature")") !=
          std::string::npos);
  REQUIRE(list_req.chunks.back().empty());

  command_manager.wipeCommands();
}

TEST_CASE("ValuesApi rejects unknown keys", "[values_api]") {
  command_manager.wipeCommands();
  hostMutableConfig().bus.write_enabled = true;
  ValuesApi api(command_manager);

  httpd_req_t read_req{};
  read_req.body = R"({"key":"missing"})";
  read_req.content_len = static_cast<int>(read_req.body.size());
  REQUIRE(ValuesApi::handleValuesRead(&read_req) == ESP_OK);
  REQUIRE(read_req.status == "404 Not Found");
  REQUIRE(read_req.final_body.find(R"("id":"read")") != std::string::npos);
  REQUIRE(read_req.final_body.find("Key 'missing' not found") !=
          std::string::npos);

  httpd_req_t write_req{};
  write_req.body = R"({"key":"missing","value":12.5})";
  write_req.content_len = static_cast<int>(write_req.body.size());
  REQUIRE(ValuesApi::handleValuesWrite(&write_req) == ESP_OK);
  REQUIRE(write_req.status == "404 Not Found");
  REQUIRE(write_req.final_body.find(R"("id":"write")") != std::string::npos);
  REQUIRE(write_req.final_body.find("Key 'missing' not found") !=
          std::string::npos);
}

TEST_CASE("ValuesApi rejects malformed and invalid writes", "[values_api]") {
  insertTestCommand();
  hostMutableConfig().bus.write_enabled = true;
  ValuesApi api(command_manager);

  httpd_req_t malformed_req{};
  malformed_req.body = R"({"key":"01","value":)";
  malformed_req.content_len = static_cast<int>(malformed_req.body.size());
  REQUIRE(ValuesApi::handleValuesWrite(&malformed_req) == ESP_OK);
  REQUIRE(malformed_req.status == "400 Bad Request");
  REQUIRE(malformed_req.final_body.find(R"("status":"failed")") !=
          std::string::npos);

  httpd_req_t invalid_value_req{};
  invalid_value_req.body = R"({"key":"01","value":"not-a-number"})";
  invalid_value_req.content_len =
      static_cast<int>(invalid_value_req.body.size());
  REQUIRE(ValuesApi::handleValuesWrite(&invalid_value_req) == ESP_OK);
  REQUIRE(invalid_value_req.status == "400 Bad Request");
  REQUIRE(invalid_value_req.final_body.find(R"("id":"write")") !=
          std::string::npos);
  REQUIRE(invalid_value_req.final_body.find("Invalid value for key '01'") !=
          std::string::npos);

  command_manager.wipeCommands();
}

TEST_CASE("ValuesApi write is rejected in read-only mode", "[values_api]") {
  insertTestCommand();
  hostMutableConfig().bus.write_enabled = false;
  ValuesApi api(command_manager);

  httpd_req_t write_req{};
  write_req.body = R"({"key":"01","value":12.5})";
  write_req.content_len = static_cast<int>(write_req.body.size());
  REQUIRE(ValuesApi::handleValuesWrite(&write_req) == ESP_OK);
  REQUIRE(write_req.status == "403 Forbidden");
  REQUIRE(write_req.final_body.find(R"("id":"write")") != std::string::npos);
  REQUIRE(write_req.final_body.find("eBUS writes disabled (read-only mode)") !=
          std::string::npos);

  command_manager.wipeCommands();
}
