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
//

#include <time.h>
typedef struct {
    char *id;
} Node;

typedef struct {
    char *id;
    char *ip;
    int tcp_port;
    int tcp_fd; // this can stay -1 if not connected yet
    time_t last_seen;
} IPTab;

int main() {
    // this function will have to auto start as this node is started
    Node n;
    IPTab tab;
    n.id = "node_01";

    // discover is called from this node by sending a packet to all subnet in the location
    // every device that recevives this packet tells back on this node that yes it can be a part of the network
    // both sengding and receiving of heartbeat packets are done by discover method
};
