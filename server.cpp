#include <iostream>
#include <fstream>
#include <string>
#include <cstring>
#include <cstdlib>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <errno.h>
#include <clocale>

using namespace std;

enum class ServerStatus {
    LISTENING,
    WAITING_CLIENT,
    RECEIVING,
    SENDING_RESPONSE,
    ERROR_HANDLING,
    DONE
};

const int SERVER_PORT = 8080;
const int TIMEOUT_SEC = 60;
const int BUFFER_SIZE = 1024;
const int BACKLOG = 5;
const char* CHAT_FILE = "chat_server.txt";

void log_msg(const string& msg) {
    cout << "[SERVER]: " << msg << endl;
    ofstream outFile(CHAT_FILE, ios::app);
    if (outFile.is_open()) {
        outFile << "[SERVER] " << msg << endl;
    }
}

string get_history_string() {
    ifstream file(CHAT_FILE);
    if (!file.is_open()) {
        return "Local history is empty.";
    }
    string line;
    string result;
    while (getline(file, line)) {
        result += line + "\n";
    }
    if (result.empty()) {
        result = "Local history is empty.";
    }
    return result;
}

int create_listening_socket() {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        log_msg("Error: failed to create a socket. Error type: " + string(strerror(errno)));
        return -1;
    }

    int opt = 1;
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        log_msg("setsockopt error: " + string(strerror(errno)));
    }

    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(SERVER_PORT);

    if (bind(sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        log_msg("bind error: " + string(strerror(errno)));
        close(sock);
        return -1;
    }

    if (listen(sock, BACKLOG) < 0) {
        log_msg("listen error: " + string(strerror(errno)));
        close(sock);
        return -1;
    }

    log_msg("Server is listening a port: " + to_string(SERVER_PORT));
    return sock;
}

bool send_all(int sock, const string& msg) {
    size_t total = 0;
    while (total < msg.length()) {
        ssize_t n = send(sock, msg.c_str() + total, msg.length() - total, 0);
        if (n <= 0) {
            log_msg("Sending error: " + string(strerror(errno)));
            return false;
        }
        total += n;
    }
    log_msg("Send: \"" + msg + "\" (" + to_string(total) + " bytes)");
    return true;
}

string recv_all_with_timeout(int sock, int timeout_sec) {
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(sock, &readfds);

    struct timeval tv;
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;

    int activity = select(sock + 1, &readfds, nullptr, nullptr, &tv);

    if (activity < 0) {
        log_msg("select error: " + string(strerror(errno)));
        return "";
    }
    if (activity == 0) {
        log_msg("Timeout for waiting for data from the client..");
        return "";
    }

    string result;
    char buffer[BUFFER_SIZE] = { 0 };
    while (true) {
        ssize_t bytes_received = recv(sock, buffer, BUFFER_SIZE - 1, 0);
        if (bytes_received < 0) {
            log_msg("Reception error: " + string(strerror(errno)));
            return "";
        }
        if (bytes_received == 0) {
            log_msg("Client has closed a connection.");
            return result;
        }
        result.append(buffer, bytes_received);
        if (bytes_received < BUFFER_SIZE - 1) {
            break;
        }
    }
    return result;
}

int main() {
    setlocale(LC_ALL, "Russian");

    ServerStatus state = ServerStatus::LISTENING;
    int listen_sock = -1;
    int client_sock = -1;

    while (state != ServerStatus::DONE) {
        switch (state) {

        case ServerStatus::LISTENING: {
            log_msg("--- State: LISTENING ---");
            listen_sock = create_listening_socket();
            if (listen_sock < 0) {
                log_msg("Failed to create a listening socket..");
                state = ServerStatus::DONE;
            }
            else {
                state = ServerStatus::WAITING_CLIENT;
            }
            break;
        }

        case ServerStatus::WAITING_CLIENT: {
            log_msg("--- State: WAITING_CLIENT ---");
            sockaddr_in client_addr{};
            socklen_t client_len = sizeof(client_addr);

            client_sock = accept(listen_sock, (struct sockaddr*)&client_addr, &client_len);
            if (client_sock < 0) {
                log_msg("accept error: " + string(strerror(errno)));
                state = ServerStatus::ERROR_HANDLING;
            }
            else {
                char client_ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
                log_msg("Client is connected: " + string(client_ip) + ":" + to_string(ntohs(client_addr.sin_port)));
                state = ServerStatus::RECEIVING;
            }
            break;
        }

        case ServerStatus::RECEIVING: {
            log_msg("--- State: RECEIVING ---");
            string request = recv_all_with_timeout(client_sock, TIMEOUT_SEC);

            if (request.empty()) {
                log_msg("Reception error or timeout. Transition to error handling..");
                state = ServerStatus::ERROR_HANDLING;
            }
            else {
                log_msg("Received from the client: \"" + request + "\"");
                if (request == "ping") {
                    state = ServerStatus::SENDING_RESPONSE;
                }
                else if (request == "history") {
                    if (send_all(client_sock, get_history_string())) {
                        state = ServerStatus::RECEIVING;
                    }
                    else {
                        state = ServerStatus::ERROR_HANDLING;
                    }
                }
                else {
                    if (send_all(client_sock, "echo: " + request)) {
                        state = ServerStatus::RECEIVING;
                    }
                    else {
                        state = ServerStatus::ERROR_HANDLING;
                    }
                }
            }
            break;
        }

        case ServerStatus::SENDING_RESPONSE: {
            log_msg("--- State: SENDING_RESPONSE ---");
            if (send_all(client_sock, "pong")) {
                state = ServerStatus::RECEIVING;
            }
            else {
                state = ServerStatus::ERROR_HANDLING;
            }
            break;
        }

        case ServerStatus::ERROR_HANDLING: {
            log_msg("--- State: ERROR_HANDLING ---");
            if (client_sock >= 0) {
                close(client_sock);
                client_sock = -1;
            }
            log_msg("Return to waiting for a new client.");
            state = ServerStatus::WAITING_CLIENT;
            break;
        }

        case ServerStatus::DONE: {
            break;
        }
        }
    }

    if (client_sock >= 0) {
        close(client_sock);
    }
    if (listen_sock >= 0) {
        close(listen_sock);
    }
    log_msg("--- COMPLETION OF WORK ---");
    return 0;
}