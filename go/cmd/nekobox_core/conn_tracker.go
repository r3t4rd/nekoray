package main

import (
	"context"
	"encoding/json"
	"net"
	"path/filepath"
	"strconv"
	"time"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/experimental/clashapi/trafficontrol"
	N "github.com/sagernet/sing/common/network"
)

type nekoConnTracker struct {
	manager  *trafficontrol.Manager
	outbound adapter.OutboundManager
}

func newNekoConnTracker(outbound adapter.OutboundManager) *nekoConnTracker {
	return &nekoConnTracker{
		manager:  trafficontrol.NewManager(),
		outbound: outbound,
	}
}

func (t *nekoConnTracker) RoutedConnection(ctx context.Context, conn net.Conn, metadata adapter.InboundContext, matchedRule adapter.Rule, matchOutbound adapter.Outbound) net.Conn {
	return trafficontrol.NewTCPTracker(conn, t.manager, metadata, t.outbound, matchedRule, matchOutbound)
}

func (t *nekoConnTracker) RoutedPacketConnection(ctx context.Context, conn N.PacketConn, metadata adapter.InboundContext, matchedRule adapter.Rule, matchOutbound adapter.Outbound) N.PacketConn {
	return trafficontrol.NewUDPTracker(conn, t.manager, metadata, t.outbound, matchedRule, matchOutbound)
}

type nekoConnJSON struct {
	ID          string `json:"ID"`
	Tag         string `json:"Tag"`
	Start       int64  `json:"Start"`
	End         int64  `json:"End"`
	Dest        string `json:"Dest"`
	RDest       string `json:"RDest"`
	Host        string `json:"Host"`
	DestIP      string `json:"DestIP"`
	DestPort    int    `json:"DestPort"`
	Network     string `json:"Network"`
	Process     string `json:"Process"`
	ProcessPath string `json:"ProcessPath"`
	Upload      int64  `json:"Upload"`
	Download    int64  `json:"Download"`
	Error       string `json:"Error"`
	Active      bool   `json:"Active"`
	State       string `json:"State"`
}

func metadataToJSON(meta trafficontrol.TrackerMetadata, active bool) nekoConnJSON {
	host := meta.Metadata.Domain
	if host == "" {
		host = meta.Metadata.Destination.Fqdn
	}
	destIP := ""
	if meta.Metadata.Destination.IsIP() {
		destIP = meta.Metadata.Destination.Addr.String()
	} else if len(meta.Metadata.DestinationAddresses) > 0 {
		destIP = meta.Metadata.DestinationAddresses[0].String()
	}
	destPort := int(meta.Metadata.Destination.Port)

	processPath := ""
	processName := ""
	if meta.Metadata.ProcessInfo != nil {
		processPath = meta.Metadata.ProcessInfo.ProcessPath
		if processPath != "" {
			processName = filepath.Base(processPath)
		} else if meta.Metadata.ProcessInfo.PackageName != "" {
			processName = meta.Metadata.ProcessInfo.PackageName
			processPath = processName
		}
	}
	if processName == "" {
		processName = "(unknown)"
	}

	displayHost := host
	if displayHost == "" {
		if destIP != "" {
			displayHost = destIP
		} else {
			displayHost = meta.Metadata.Destination.String()
		}
	}

	dest := displayHost
	if destPort > 0 {
		dest = net.JoinHostPort(displayHost, strconv.Itoa(destPort))
	}
	rdest := destIP
	if rdest != "" && destPort > 0 {
		rdest = net.JoinHostPort(destIP, strconv.Itoa(destPort))
	}

	tag := meta.Outbound
	if tag == "" && len(meta.Chain) > 0 {
		tag = meta.Chain[0]
	}

	end := int64(0)
	if !active && !meta.ClosedAt.IsZero() {
		end = meta.ClosedAt.Unix()
	}

	var up, down int64
	if meta.Upload != nil {
		up = meta.Upload.Load()
	}
	if meta.Download != nil {
		down = meta.Download.Load()
	}

	state := "idle"
	errMsg := ""
	netName := string(meta.Metadata.Network)
	if up+down > 0 {
		state = "ok"
	} else if active {
		state = "wait"
	} else if netName == "tcp" {
		dur := time.Since(meta.CreatedAt)
		if !meta.ClosedAt.IsZero() {
			dur = meta.ClosedAt.Sub(meta.CreatedAt)
		}
		if dur <= 12*time.Second {
			state = "fail"
			errMsg = "no response"
		}
	}

	return nekoConnJSON{
		ID:          meta.ID.String(),
		Tag:         tag,
		Start:       meta.CreatedAt.Unix(),
		End:         end,
		Dest:        dest,
		RDest:       rdest,
		Host:        displayHost,
		DestIP:      destIP,
		DestPort:    destPort,
		Network:     netName,
		Process:     processName,
		ProcessPath: processPath,
		Upload:      up,
		Download:    down,
		Error:       errMsg,
		Active:      active,
		State:       state,
	}
}

func (t *nekoConnTracker) listJSON() string {
	if t == nil || t.manager == nil {
		return "[]"
	}
	out := make([]nekoConnJSON, 0, 128)
	for _, meta := range t.manager.Connections() {
		out = append(out, metadataToJSON(meta, true))
	}
	for _, meta := range t.manager.ClosedConnections() {
		if !meta.ClosedAt.IsZero() && time.Since(meta.ClosedAt) > 2*time.Minute {
			continue
		}
		out = append(out, metadataToJSON(meta, false))
	}
	b, err := json.Marshal(out)
	if err != nil {
		return "[]"
	}
	return string(b)
}
