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

enum class ClientStatus {
    DISCONNECTED,
    CONNECTING,
    SENDING_MESSAGE,
    WAITING_RESPONSE,
    ERROR_HANDLING,
    DONE
};

const int SERVER_PORT = 8080;
const char* SERVER_IP = "127.0.0.1";
const int TIMEOUT_SEC = 30;
const int MAX_RETRIES = 3;
const int BUFFER_SIZE = 1024;
const char* CHAT_FILE = "chat_client.txt";

void log_msg(const string& msg) {
    cout << "[CLIENT]: " << msg << endl;
    ofstream outFile(CHAT_FILE, ios::app);
    if (outFile.is_open()) {
        outFile << "[CLIENT] " << msg << endl;
    }
}

void show_local_history() {
    ifstream file(CHAT_FILE);
    if (!file.is_open()) {
        cout << "[CLIENT]: Local history is empty." << endl;
        return;
    }
    string line;
    cout << "===== LOCAL HISTORY =====" << endl;
    while (getline(file, line)) {
        cout << line << endl;
    }
    cout << "=============================" << endl;
}

int create_and_connect_socket() {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        log_msg("Error: failed to create a socket. Error type: " + string(strerror(errno)));
        return -1;
    }

    sockaddr_in server_addr{};
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(SERVER_PORT);

    if (inet_pton(AF_INET, SERVER_IP, &server_addr.sin_addr) <= 0) {
        log_msg("Invalid server address");
        close(sock);
        return -1;
    }

    if (connect(sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        log_msg("Error: failed to connect with a server. Error type: " + string(strerror(errno)));
        close(sock);
        return -1;
    }

    log_msg("Connected with a server successfuly.");
    return sock;
}

bool send_all(int sock, const string& msg) {
    size_t total = 0;
    while (total < msg.length()) {
        ssize_t n = send(sock, msg.c_str() + total, msg.length() - total, 0);
        if (n <= 0) {
            log_msg("Error: failed to send a message. Error type: " + string(strerror(errno)));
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
        log_msg("Error of select: " + string(strerror(errno)));
        return "";
    }
    if (activity == 0) {
        log_msg("Timeout of waiting response.");
        return "";
    }

    string result;
    char buffer[BUFFER_SIZE] = { 0 };
    while (true) {
        ssize_t bytes_received = recv(sock, buffer, BUFFER_SIZE - 1, 0);
        if (bytes_received < 0) {
            log_msg("Receiving error: " + string(strerror(errno)));
            return "";
        }
        if (bytes_received == 0) {
            log_msg("Server has closed a connection.");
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

    ClientStatus state = ClientStatus::DISCONNECTED;
    int sock = -1;
    int retry_count = 0;
    bool last_was_ping = false;

    while (state != ClientStatus::DONE) {
        switch (state) {

        case ClientStatus::DISCONNECTED: {
            log_msg("--- State: DISCONNECTED ---");
            if (retry_count >= MAX_RETRIES) {
                log_msg("The number of attempts has been exceeded. Work is being terminated..");
                state = ClientStatus::DONE;
                break;
            }
            state = ClientStatus::CONNECTING;
            break;
        }

        case ClientStatus::CONNECTING: {
            log_msg("--- State: CONNECTING ---");
            sock = create_and_connect_socket();
            if (sock < 0) {
                log_msg("Failed to connect. Transition to error state.");
                state = ClientStatus::ERROR_HANDLING;
            }
            else {
                retry_count = 0;
                state = ClientStatus::SENDING_MESSAGE;
            }
            break;
        }

        case ClientStatus::SENDING_MESSAGE: {
            log_msg("--- State: SENDING_MESSAGE ---");
            cout << "[CLIENT] Enter a message (ping / history / lhistory / exit / gerror / another message): ";
            string msg;
            if (!getline(cin, msg)) {
                state = ClientStatus::DONE;
                break;
            }
            if (msg.empty()) {
                continue;
            }
            if (msg == "exit") {
                state = ClientStatus::DONE;
                break;
            }
            if (msg == "history") {
                if (send_all(sock, "history")) {
                    state = ClientStatus::WAITING_RESPONSE;
                }
                else {
                    state = ClientStatus::ERROR_HANDLING;
                }
                break;
            }
            if (msg == "lhistory") {
                show_local_history();
                break;
            }
            if (msg == "gerror") {
                state = ClientStatus::ERROR_HANDLING;
                break;
            }
            last_was_ping = (msg == "ping");
            if (send_all(sock, msg)) {
                state = ClientStatus::WAITING_RESPONSE;
            }
            else {
                state = ClientStatus::ERROR_HANDLING;
            }
            break;
        }

        case ClientStatus::WAITING_RESPONSE: {
            log_msg("--- State: WAITING_RESPONSE ---");
            string response = recv_all_with_timeout(sock, TIMEOUT_SEC);

            if (response.empty()) {
                log_msg("Empty response or timeout.");
                state = ClientStatus::ERROR_HANDLING;
            }
            else if (last_was_ping) {
                if (response == "pong") {
                    log_msg("pong received — keep-alive succeed.");
                    state = ClientStatus::SENDING_MESSAGE;
                }
                else {
                    log_msg("pong has been waited, received: \"" + response + "\"");
                    state = ClientStatus::ERROR_HANDLING;
                }
            }
            else {
                log_msg("Response: \"" + response + "\"");
                state = ClientStatus::SENDING_MESSAGE;
            }
            break;
        }

        case ClientStatus::ERROR_HANDLING: {
            log_msg("--- State: ERROR_HANDLING ---");
            if (sock >= 0) {
                close(sock);
                sock = -1;
            }
            retry_count++;
            log_msg("Reconnection attempt " + to_string(retry_count) + "/" + to_string(MAX_RETRIES));
            sleep(1);
            state = ClientStatus::DISCONNECTED;
            break;
        }

        case ClientStatus::DONE: {
            break;
        }
        }
    }

    if (sock >= 0) {
        close(sock);
    }
    log_msg("--- COMPLETION OF WORK ---");
    return 0;
}
