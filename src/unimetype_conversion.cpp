#include "unimetype_conversion.hpp"

#include <boost/asio/io_context.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <string>

namespace tipe {

bool confirmWithUnimeType(unsigned short port, std::string_view input,
                         std::string_view candidate) noexcept {
  using namespace boost;
  using namespace std::chrono_literals;
  namespace http = beast::http;
  using nlohmann::json;
  try {
    std::string content = json{
        {"operation", "convert"}, {"input", input},
        {"enabled_languages", {"chinese", "english"}},
        {"primary_language", "chinese"}}.dump();
    for (size_t pos = content.find('<'); pos != content.npos; pos = content.find('<', pos + 6))
      content.replace(pos, 1, "\\u003c");
    http::request<http::string_body> request{http::verb::post, "/v1/chat/completions", 11};
    request.set(http::field::host, "127.0.0.1");
    request.set(http::field::content_type, "application/json");
    request.keep_alive(false);
    request.body() = json{
        {"model", "tipe-transliteration"}, {"temperature", 0},
        {"max_tokens", 160},
        {"messages", {{{"role", "user"}, {"content", content}}}}}.dump();
    request.prepare_payload();

    asio::io_context io;
    beast::tcp_stream stream(io);
    beast::flat_buffer buffer;
    http::response_parser<http::string_body> response;
    response.body_limit(16 * 1024);
    stream.expires_after(2400ms);
    stream.async_connect({asio::ip::address_v4::loopback(), port},
        [&](beast::error_code error) {
      if (error) return;
      http::async_write(stream, request, [&](beast::error_code error, size_t) {
        if (error) return;
        http::async_read(stream, buffer, response, [](beast::error_code, size_t) {});
      });
    });
    io.run();
    if (!response.is_done() || response.get().result() != http::status::ok)
      return false;
    auto body = json::parse(response.get().body());
    const auto &choice = body.at("choices").at(0);
    if (choice.at("finish_reason") != "stop") return false;
    auto model_text = choice.at("message").at("content").get<std::string>();
    std::string proposed(candidate);
    // The model may omit spaces next to Chinese. Only confirmation uses this
    // comparison. The inserted candidate retains the exact original spans.
    std::erase(model_text, ' ');
    std::erase(proposed, ' ');
    return model_text == proposed;
  } catch (const std::exception &) {
    return false;
  }
}

} // namespace tipe
