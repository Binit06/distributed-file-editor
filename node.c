// this node creates itself by giving it an id
// it then opens a port on your system to search for other devices on the same port
// every node it finds on the subnet with the same port open it tried to use the sync protocol with them
// this is a simple handshake protocol that does a syn + ack loop to update the tables on the new device id and there ip
// both nodes share data with each other which they have
// once a file is saved from a node a new sync is sent from the node to all other nodes in its connection
// each node does a diff to check for any changes and update the same for the user
// the node constantly looks for new nodes in the background on which it can share the data for making a loop
// this lookup is not be done using a while true loop but rather a daemon that just reacts to the changes to the nearby connections
// upon every save to the file each data is vector versioned so that the forward versions could be directly taken while in case of conflict the node starts a diff service on the editor
// the diff service shall show the data that has conflicts and the user can choose the best options
// every 15 seconds a heartbeat is sent to all the nodes to determine if all the nodes are still connected + to allow a consensus on the data that everyone has and the data with 2/3rd majority takes priority over the minority data are told to update the file as there changes has been rejected by the majority (fking majoritarian system fk yeah)
// do not take this into consideration, the plan has changed a lot and read the comments on the functions to get an idea of how things work

#include <time.h>
typedef struct {
    char *id;
} node;

typedef struct {
    char *id;
    char *ip;
    int tcp_port;
    int tcp_fd; // this can stay -1 if not connected yet
    time_t last_seen;
} iptab;

int main() {
    // the node calls upon the network to first discover every node that is there in this subnet
    // once the connection is established a discover request is sent from the node to tell all the other nodes that someone is there open the gates
    // automatically the network has a recv action that when sees a udp request make a tcp call to the network to see if it is still there
    // if so the node is added to the iptab
    // the same happens on the other node as well when the connect request succeeds it also adds the sender ip to the ip tab
    // now all of the nodes that responded to the discover know each other and can talk to each other
};
